#include "etsy.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <algorithm>
#include <WiFiClientSecure.h>
#include "certs.h"
#include "config.h"
#include "text.h"

namespace etsy {

static const char* API_BASE = "https://api.etsy.com/v3/application";
static const char* TOKEN_URL = "https://api.etsy.com/v3/public/oauth/token";
static const int PAGE_SIZE = 25;  // keeps each streamed page small in RAM

static String accessToken;
static uint32_t accessExpiresMs = 0;

static String errorFromBody(int code, const String& body) {
    JsonDocument doc;
    String msg;
    if (deserializeJson(doc, body) == DeserializationError::Ok) {
        const char* e = doc["error_description"] | (doc["error"] | "");
        msg = e;
    }
    if (!msg.length()) msg = body.substring(0, 80);
    return "HTTP " + String(code) + ": " + msg;
}

static bool refreshAccessToken(String& err) {
    WiFiClientSecure client;
    client.setCACert(ETSY_ROOT_CAS);
    HTTPClient http;
    http.setTimeout(15000);
    if (!http.begin(client, TOKEN_URL)) {
        err = "token: connect failed";
        return false;
    }
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    String body = "grant_type=refresh_token&client_id=" + urlEncode(cfg.apiKey) +
                  "&refresh_token=" + urlEncode(cfg.refreshToken);
    int code = http.POST(body);
    String resp = http.getString();
    http.end();
    if (code != 200) {
        err = code < 0 ? "token: " + HTTPClient::errorToString(code) : "token " + errorFromBody(code, resp);
        if (code == 400 || code == 401) err += " (re-run etsy_setup.py)";
        return false;
    }
    JsonDocument doc;
    if (deserializeJson(doc, resp)) {
        err = "token: bad JSON";
        return false;
    }
    accessToken = doc["access_token"] | "";
    int expiresIn = doc["expires_in"] | 3600;
    accessExpiresMs = millis() + (uint32_t)(expiresIn - 120) * 1000;  // refresh 2 min early
    String newRefresh = doc["refresh_token"] | "";
    if (newRefresh.length()) configSaveRefreshToken(newRefresh);
    if (!accessToken.length()) {
        err = "token: empty access_token";
        return false;
    }
    return true;
}

static bool ensureToken(String& err) {
    if (accessToken.length() && (int32_t)(accessExpiresMs - millis()) > 0) return true;
    return refreshAccessToken(err);
}

// GET an API path and stream-parse the JSON body through `filter` into `doc`.
static bool apiGet(const String& path, JsonDocument& filter, JsonDocument& doc, String& err) {
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!ensureToken(err)) return false;
        WiFiClientSecure client;
        client.setCACert(ETSY_ROOT_CAS);
        HTTPClient http;
        http.useHTTP10(true);  // no chunked encoding, so the body can be streamed into the parser
        http.setTimeout(20000);
        if (!http.begin(client, String(API_BASE) + path)) {
            err = "connect failed";
            return false;
        }
        http.addHeader("x-api-key", cfg.apiKey + ":" + cfg.apiSecret);
        http.addHeader("Authorization", "Bearer " + accessToken);
        int code = http.GET();
        if (code == 200) {
            DeserializationError e =
                deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
            http.end();
            if (e) {
                err = String("JSON: ") + e.c_str();
                return false;
            }
            return true;
        }
        String body = code > 0 ? http.getString() : "";
        http.end();
        if (code == 401 && attempt == 0) {  // token revoked or expired early: refresh and retry
            accessToken = "";
            continue;
        }
        if (code < 0) err = HTTPClient::errorToString(code);
        else if (code == 429) err = "Etsy rate limit, try later";
        else err = errorFromBody(code, body);
        return false;
    }
    return false;
}

// Etsy Money object -> minor units (cents; whole yen for JPY).
static int64_t minorUnits(JsonVariantConst m) {
    int64_t amount = m["amount"] | (int64_t)0;
    long divisor = m["divisor"] | 100L;
    long want = !strcmp(m["currency_code"] | "", "JPY") ? 1 : 100;
    return divisor > 0 ? amount * want / divisor : amount;
}

static void buildReceiptFilter(JsonDocument& f) {
    f["count"] = true;
    JsonObject r = f["results"][0].to<JsonObject>();
    for (const char* k : {"receipt_id", "name", "formatted_address", "status", "message_from_buyer",
                          "is_paid", "is_shipped", "is_gift", "gift_message", "created_timestamp",
                          "grandtotal", "subtotal", "total_shipping_cost", "total_tax_cost",
                          "total_vat_cost", "discount_amt"})
        r[k] = true;
    JsonObject s = r["shipments"][0].to<JsonObject>();
    s["carrier_name"] = true;
    s["tracking_code"] = true;
    s["shipment_notification_timestamp"] = true;
    JsonObject t = r["transactions"][0].to<JsonObject>();
    for (const char* k : {"title", "quantity", "sku", "price", "is_digital", "shipping_method",
                          "shipping_upgrade", "expected_ship_date", "shipped_timestamp"})
        t[k] = true;
    JsonObject v = t["variations"][0].to<JsonObject>();
    v["formatted_name"] = true;
    v["formatted_value"] = true;
}

static Order parseReceipt(JsonObjectConst r) {
    Order o;
    o.receiptId = r["receipt_id"].as<uint64_t>();
    o.buyer = htmlDecode(r["name"] | "", 60);
    o.address = htmlDecode(r["formatted_address"] | "", 300);
    o.status = r["status"] | "";
    o.buyerMsg = htmlDecode(r["message_from_buyer"] | "", 800);
    o.giftMsg = htmlDecode(r["gift_message"] | "", 400);
    o.isGift = r["is_gift"] | false;
    o.isPaid = r["is_paid"] | false;
    o.isShipped = r["is_shipped"] | false;
    o.created = r["created_timestamp"] | 0L;
    o.total = fmtMoney(r["grandtotal"]);
    o.subtotal = fmtMoney(r["subtotal"]);
    o.shipping = fmtMoney(r["total_shipping_cost"]);
    o.tax = fmtMoney(r["total_tax_cost"]);
    long disc = r["discount_amt"]["amount"] | 0L;
    if (disc) o.discount = fmtMoney(r["discount_amt"]);
    o.subtotalMinor = minorUnits(r["subtotal"]);
    o.shippingMinor = minorUnits(r["total_shipping_cost"]);
    o.taxMinor = minorUnits(r["total_tax_cost"]) + minorUnits(r["total_vat_cost"]);

    for (JsonObjectConst t : r["transactions"].as<JsonArrayConst>()) {
        OrderItem it;
        it.title = htmlDecode(t["title"] | "", 140);
        it.qty = t["quantity"] | 1;
        it.sku = t["sku"] | "";
        it.price = fmtMoney(t["price"]);
        it.digital = t["is_digital"] | false;
        for (JsonObjectConst v : t["variations"].as<JsonArrayConst>()) {
            if (it.options.length()) it.options += '\n';
            it.options += htmlDecode(v["formatted_name"] | "", 60);
            it.options += ": ";
            it.options += htmlDecode(v["formatted_value"] | "", 400);
        }
        time_t esd = t["expected_ship_date"] | 0L;
        if (esd && (!o.shipBy || esd < o.shipBy)) o.shipBy = esd;
        time_t sts = t["shipped_timestamp"] | 0L;
        if (sts > o.shippedAt) o.shippedAt = sts;
        if (!o.shipMethod.length()) {
            o.shipMethod = htmlDecode(t["shipping_method"] | "", 80);
            String up = htmlDecode(t["shipping_upgrade"] | "", 80);
            if (up.length()) o.shipMethod += (o.shipMethod.length() ? " + " : "") + up;
        }
        o.items.push_back(std::move(it));
    }
    for (JsonObjectConst s : r["shipments"].as<JsonArrayConst>()) {  // keep the latest shipment
        o.carrier = s["carrier_name"] | "";
        o.tracking = s["tracking_code"] | "";
        time_t ts = s["shipment_notification_timestamp"] | 0L;
        if (ts > o.shippedAt) o.shippedAt = ts;
    }
    return o;
}

static String receiptsPath(const String& query, int limit, int offset) {
    return "/shops/" + cfg.shopId + "/receipts?" + query + "&sort_order=desc&limit=" + String(limit) +
           "&offset=" + String(offset);
}

bool fetchOrders(Filter f, int maxOrders, FetchResult& out, String& err) {
    out.orders.clear();
    out.total = 0;
    JsonDocument filter;
    buildReceiptFilter(filter);
    String query = f == Filter::ToShip ? "was_paid=true&was_shipped=false&was_canceled=false"
                                       : "was_shipped=true&sort_on=updated";
    for (int offset = 0; offset < maxOrders; offset += PAGE_SIZE) {
        int limit = min(PAGE_SIZE, maxOrders - offset);
        JsonDocument doc;
        if (!apiGet(receiptsPath(query, limit, offset), filter, doc, err)) return false;
        out.total = doc["count"] | 0;
        JsonArrayConst results = doc["results"];
        for (JsonObjectConst r : results) out.orders.push_back(parseReceipt(r));
        if ((int)results.size() < limit || (int)out.orders.size() >= out.total) break;
    }
    return true;
}

bool forEachShipped(const String& query, const std::function<bool(const Order&)>& cb, int& total, String& err) {
    JsonDocument filter;
    buildReceiptFilter(filter);
    String q = "was_shipped=true&sort_on=created";
    if (query.length()) q += "&" + query;
    total = 0;
    for (int offset = 0;; offset += PAGE_SIZE) {
        JsonDocument doc;
        if (!apiGet(receiptsPath(q, PAGE_SIZE, offset), filter, doc, err)) return false;
        total = doc["count"] | 0;
        JsonArrayConst results = doc["results"];
        for (JsonObjectConst r : results)
            if (!cb(parseReceipt(r))) return true;
        if ((int)results.size() < PAGE_SIZE || offset + PAGE_SIZE >= total) return true;
    }
}

bool fetchUndelivered(time_t minCreated, std::vector<uint64_t>& ids, String& err) {
    ids.clear();
    JsonDocument filter;
    filter["count"] = true;
    filter["results"][0]["receipt_id"] = true;
    String q = "was_shipped=true&was_delivered=false&was_canceled=false&sort_on=created";
    if (minCreated > 0) q += "&min_created=" + String((long)minCreated);
    const int limit = 100;  // only ids survive the filter, so big pages are cheap on RAM
    for (int offset = 0;; offset += limit) {
        JsonDocument doc;
        if (!apiGet(receiptsPath(q, limit, offset), filter, doc, err)) return false;
        int total = doc["count"] | 0;
        JsonArrayConst results = doc["results"];
        for (JsonObjectConst r : results) ids.push_back(r["receipt_id"].as<uint64_t>());
        if ((int)results.size() < limit || offset + limit >= total) break;
    }
    std::sort(ids.begin(), ids.end());
    return true;
}

bool fetchReceipt(uint64_t id, Order& o, String& err) {
    JsonDocument full;
    buildReceiptFilter(full);
    JsonDocument filter;
    filter.set(full["results"][0]);
    JsonDocument doc;
    char buf[24];
    snprintf(buf, sizeof buf, "%llu", (unsigned long long)id);
    if (!apiGet("/shops/" + cfg.shopId + "/receipts/" + buf, filter, doc, err)) return false;
    o = parseReceipt(doc.as<JsonObjectConst>());
    return o.receiptId == id;
}

static bool containsCI(const char* hay, const char* needle) {
    String h = hay;
    h.toLowerCase();
    return h.indexOf(needle) >= 0;
}

bool fetchPayouts(time_t from, time_t to, std::vector<Payout>& out, int& scanned, String& err, LedgerLatest* latest) {
    out.clear();
    scanned = 0;
    JsonDocument filter;
    filter["count"] = true;
    JsonObject r = filter["results"][0].to<JsonObject>();
    for (const char* k : {"entry_id", "amount", "currency", "description", "ledger_type", "reference_type",
                          "created_timestamp", "balance", "sequence_number"})
        r[k] = true;
    const int limit = 100;
    for (int offset = 0;; offset += limit) {
        String path = "/shops/" + cfg.shopId + "/payment-account/ledger-entries?min_created=" + String((long)from) +
                      "&max_created=" + String((long)to) + "&limit=" + String(limit) + "&offset=" + String(offset);
        JsonDocument doc;
        if (!apiGet(path, filter, doc, err)) return false;
        int total = doc["count"] | 0;
        JsonArrayConst results = doc["results"];
        for (JsonObjectConst e : results) {
            scanned++;
            int64_t seq = e["sequence_number"] | (int64_t)0;
            if (latest && (!latest->found || seq > latest->seq)) {
                latest->found = true;
                latest->seq = seq;
                latest->balance = e["balance"] | (int64_t)0;
                latest->at = e["created_timestamp"] | 0L;
                latest->cur = e["currency"] | "";
            }
            const char* type = e["ledger_type"] | "";
            const char* desc = e["description"] | "";
            const char* ref = e["reference_type"] | "";
            bool payout = containsCI(type, "disburse") || containsCI(desc, "disburse") || containsCI(ref, "disburse");
            if (!payout) continue;
            Payout p = {};
            p.entryId = e["entry_id"].as<uint64_t>();
            p.created = e["created_timestamp"] | 0L;
            p.amount = e["amount"] | 0L;
            copyStr(p.cur, sizeof p.cur, e["currency"] | "");
            p.returned = containsCI(type, "return") || containsCI(desc, "return") || containsCI(type, "fail") ||
                         containsCI(desc, "fail");
            out.push_back(p);
        }
        if ((int)results.size() < limit || offset + limit >= total) break;
    }
    return true;
}

static bool receiptCount(const String& query, int& count, String& err) {
    JsonDocument filter;
    filter["count"] = true;
    JsonDocument doc;
    if (!apiGet("/shops/" + cfg.shopId + "/receipts?limit=1" + query, filter, doc, err)) return false;
    count = doc["count"] | -1;
    return count >= 0;
}

bool fetchOrderCounts(OrderCounts& c, String& err) {
    if (!receiptCount("", c.received, err) || !receiptCount("&was_canceled=true", c.canceled, err)) return false;
    JsonDocument filter;
    filter["transaction_sold_count"] = true;
    JsonDocument doc;
    if (apiGet("/shops/" + cfg.shopId, filter, doc, err)) c.itemsSold = doc["transaction_sold_count"] | -1;
    return true;
}

bool fetchReceiptNet(uint64_t receiptId, int64_t& net, String& cur, String& err) {
    JsonDocument filter;
    JsonObject r = filter["results"][0].to<JsonObject>();
    r["amount_net"] = true;
    r["currency"] = true;
    char path[96];
    snprintf(path, sizeof path, "/receipts/%llu/payments", (unsigned long long)receiptId);
    JsonDocument doc;
    if (!apiGet("/shops/" + cfg.shopId + path, filter, doc, err)) return false;
    net = 0;
    cur = "";
    for (JsonObjectConst p : doc["results"].as<JsonArrayConst>()) {
        net += minorUnits(p["amount_net"]);
        if (!cur.length()) cur = p["amount_net"]["currency_code"] | (p["currency"] | "");
    }
    return true;
}

bool fetchShopCreated(time_t& created, String& err) {
    JsonDocument filter;
    filter["created_timestamp"] = true;
    JsonDocument doc;
    if (!apiGet("/shops/" + cfg.shopId, filter, doc, err)) return false;
    created = doc["created_timestamp"] | 0L;
    return created > 0;
}

bool rawGet(const String& path, String& body, String& err) {
    if (!ensureToken(err)) return false;
    WiFiClientSecure client;
    client.setCACert(ETSY_ROOT_CAS);
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(20000);
    if (!http.begin(client, String(API_BASE) + path)) {
        err = "connect failed";
        return false;
    }
    http.addHeader("x-api-key", cfg.apiKey + ":" + cfg.apiSecret);
    http.addHeader("Authorization", "Bearer " + accessToken);
    int code = http.GET();
    body = "";
    if (code > 0) {
        WiFiClient& s = http.getStream();
        uint32_t t0 = millis();
        while (body.length() < 12000 && millis() - t0 < 15000 && (s.connected() || s.available())) {
            int c = s.read();
            if (c < 0) {
                delay(2);
                continue;
            }
            body += (char)c;
        }
    }
    http.end();
    if (code != 200) err = code < 0 ? HTTPClient::errorToString(code) : "HTTP " + String(code);
    return code > 0;
}

ShipRow toRow(const Order& o) {
    ShipRow r = {};
    r.id = o.receiptId;
    r.created = o.created;
    r.shippedAt = o.shippedAt;
    copyStr(r.buyer, sizeof r.buyer, o.buyer);
    copyStr(r.total, sizeof r.total, o.total);
    if (!o.items.empty()) {
        String t = o.items[0].title;
        int nl = t.indexOf('\n');
        copyStr(r.item, sizeof r.item, nl < 0 ? t : t.substring(0, nl));
    }
    copyStr(r.carrier, sizeof r.carrier, o.carrier);
    copyStr(r.tracking, sizeof r.tracking, o.tracking);
    r.items = o.itemCount();
    if (o.isGift) r.flags |= SF_GIFT;
    if (o.buyerMsg.length()) r.flags |= SF_MSG;
    if (o.hasPersonalization()) r.flags |= SF_PERS;
    r.flags |= o.colorFlags();
    bool allDigital = !o.items.empty();
    for (auto& it : o.items)
        if (!it.digital) allDigital = false;
    if (allDigital) r.flags |= SF_DIGITAL;
    r.state = allDigital ? SS_DIGITAL : SS_UNKNOWN;
    return r;
}

bool fetchShopName(String& err) {
    JsonDocument filter;
    filter["shop_name"] = true;
    JsonDocument doc;
    if (!apiGet("/shops/" + cfg.shopId, filter, doc, err)) return false;
    const char* name = doc["shop_name"] | "";
    if (*name && cfg.shopName != name) {
        cfg.shopName = name;
        configSave();
    }
    return true;
}

}  // namespace etsy
