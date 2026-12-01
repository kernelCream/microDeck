#include "store.h"
#include <SPI.h>
#include "config.h"
#include "ship.h"

// Cardputer ADV microSD slot
static const int SD_SCK = 40, SD_MISO = 39, SD_MOSI = 14, SD_CS = 12;

void copyStr(char* dst, size_t n, const String& src) {
    size_t len = min(src.length(), n - 1);
    // Don't cut a UTF-8 character in half.
    while (len > 0 && len < src.length() && ((uint8_t)src[len] & 0xC0) == 0x80) len--;
    memcpy(dst, src.c_str(), len);
    dst[len] = 0;
}

const char* shipStateLabel(uint8_t s) {
    switch (s) {
        case SS_SHIPPED: return "Shipped";
        case SS_PRE: return "Pre-transit";
        case SS_TRANSIT: return "In transit";
        case SS_OFD: return "Out for delivery";
        case SS_DELIVERED: return "Delivered";
        case SS_ALERT: return "Delivery alert";
        case SS_DIGITAL: return "Digital";
        default: return "Shipped";
    }
}

namespace store {

static bool mounted = false;

static void mkdirs(const String& path) {
    int i = 1;
    while (true) {
        int j = path.indexOf('/', i);
        String part = j < 0 ? path : path.substring(0, j);
        if (!SD.exists(part)) SD.mkdir(part);
        if (j < 0) break;
        i = j + 1;
    }
}

bool begin() {
    if (mounted) return true;
    SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, SPI, 25000000) || SD.cardType() == CARD_NONE) {
        SD.end();
        Serial.println("SD: no card");
        return false;
    }
    mounted = true;
    Serial.println("SD: " + sdInfo());
    return true;
}

bool hasSd() { return mounted; }

String sdInfo() {
    if (!mounted) return "no card";
    char buf[48];
    snprintf(buf, sizeof buf, "%.1f GB, %.1f MB used", SD.cardSize() / 1e9, SD.usedBytes() / 1e6);
    return buf;
}

String dir() {
    String d = "/etsy/" + (cfg.shopId.length() ? cfg.shopId : String("none"));
    if (mounted) {
        static String made;
        if (made != d) {
            mkdirs(d + "/r");
            made = d;
        }
    }
    return d;
}

bool readJson(const String& name, JsonDocument& doc) {
    if (!mounted) return false;
    String path = dir() + "/" + name;
    if (!SD.exists(path)) return false;
    File f = SD.open(path, FILE_READ);
    if (!f) return false;
    bool ok = !deserializeJson(doc, f);
    f.close();
    return ok;
}

bool writeJson(const String& name, JsonDocument& doc) {
    if (!mounted) return false;
    File f = SD.open(dir() + "/" + name, FILE_WRITE);
    if (!f) return false;
    bool ok = serializeJson(doc, f) > 0;
    f.close();
    return ok;
}

void removeFile(const String& name) {
    if (mounted) SD.remove(dir() + "/" + name);
}

static String orderPath(uint64_t id) {
    char buf[24];
    snprintf(buf, sizeof buf, "%llu", (unsigned long long)id);
    return dir() + "/r/" + buf + ".json";
}

bool saveOrder(const Order& o) {
    if (!mounted) return false;
    JsonDocument d;
    d["id"] = o.receiptId;
    d["buyer"] = o.buyer;
    d["addr"] = o.address;
    d["status"] = o.status;
    d["msg"] = o.buyerMsg;
    d["giftmsg"] = o.giftMsg;
    d["method"] = o.shipMethod;
    d["carrier"] = o.carrier;
    d["track"] = o.tracking;
    d["total"] = o.total;
    d["sub"] = o.subtotal;
    d["ship"] = o.shipping;
    d["tax"] = o.tax;
    d["disc"] = o.discount;
    d["gift"] = o.isGift;
    d["paid"] = o.isPaid;
    d["shipped"] = o.isShipped;
    d["created"] = (long)o.created;
    d["shipby"] = (long)o.shipBy;
    d["shippedat"] = (long)o.shippedAt;
    JsonArray items = d["items"].to<JsonArray>();
    for (auto& it : o.items) {
        JsonObject j = items.add<JsonObject>();
        j["t"] = it.title;
        j["q"] = it.qty;
        j["sku"] = it.sku;
        j["p"] = it.price;
        j["o"] = it.options;
        j["d"] = it.digital;
    }
    File f = SD.open(orderPath(o.receiptId), FILE_WRITE);
    if (!f) return false;
    bool ok = serializeJson(d, f) > 0;
    f.close();
    return ok;
}

bool loadOrder(uint64_t id, Order& o) {
    if (!mounted) return false;
    String path = orderPath(id);
    if (!SD.exists(path)) return false;
    File f = SD.open(path, FILE_READ);
    if (!f) return false;
    JsonDocument d;
    bool bad = (bool)deserializeJson(d, f);
    f.close();
    if (bad) return false;
    o = Order();
    o.receiptId = d["id"].as<uint64_t>();
    o.buyer = d["buyer"] | "";
    o.address = d["addr"] | "";
    o.status = d["status"] | "";
    o.buyerMsg = d["msg"] | "";
    o.giftMsg = d["giftmsg"] | "";
    o.shipMethod = d["method"] | "";
    o.carrier = d["carrier"] | "";
    o.tracking = d["track"] | "";
    o.total = d["total"] | "";
    o.subtotal = d["sub"] | "";
    o.shipping = d["ship"] | "";
    o.tax = d["tax"] | "";
    o.discount = d["disc"] | "";
    o.isGift = d["gift"] | false;
    o.isPaid = d["paid"] | false;
    o.isShipped = d["shipped"] | false;
    o.created = d["created"] | 0L;
    o.shipBy = d["shipby"] | 0L;
    o.shippedAt = d["shippedat"] | 0L;
    for (JsonObjectConst j : d["items"].as<JsonArrayConst>()) {
        OrderItem it;
        it.title = j["t"] | "";
        it.qty = j["q"] | 1;
        it.sku = j["sku"] | "";
        it.price = j["p"] | "";
        it.options = j["o"] | "";
        it.digital = j["d"] | false;
        o.items.push_back(std::move(it));
    }
    return o.receiptId == id;
}

}  // namespace store
