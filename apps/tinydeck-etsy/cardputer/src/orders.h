#pragma once
#include <Arduino.h>
#include <vector>

struct OrderItem {
    String title;
    uint16_t qty = 1;
    String sku;
    String price;    // formatted unit price
    String options;  // "Name: value" lines (variations + personalization), '\n' separated
    bool digital = false;
};

// One Etsy receipt, trimmed to what's needed to fulfil it.
struct Order {
    uint64_t receiptId = 0;
    String buyer;
    String address;  // Etsy's formatted_address, '\n' separated
    String status;
    String buyerMsg;
    String giftMsg;
    String shipMethod;
    String carrier;
    String tracking;
    String total, subtotal, shipping, tax, discount;
    int64_t subtotalMinor = 0, shippingMinor = 0, taxMinor = 0;  // for the pending estimate
    bool isGift = false;
    bool isPaid = false;
    bool isShipped = false;
    time_t created = 0;
    time_t shipBy = 0;     // earliest expected_ship_date across items
    time_t shippedAt = 0;
    std::vector<OrderItem> items;

    int itemCount() const {
        int n = 0;
        for (auto& it : items) n += it.qty;
        return n;
    }
    // SF_BLACK / SF_PURPLE from the items' color variations ("Color: Black").
    uint8_t colorFlags() const {
        uint8_t f = 0;
        for (auto& it : items) {
            int start = 0;
            while (start < (int)it.options.length()) {
                int end = it.options.indexOf('\n', start);
                if (end < 0) end = it.options.length();
                String line = it.options.substring(start, end);
                line.toLowerCase();
                int colon = line.indexOf(':');
                if (colon > 0 && line.substring(0, colon).indexOf("colo") >= 0) {
                    if (line.indexOf("black", colon) > 0) f |= 16;
                    if (line.indexOf("purple", colon) > 0) f |= 32;
                }
                start = end + 1;
            }
        }
        return f;
    }
    bool hasPersonalization() const {
        for (auto& it : items)
            if (it.options.indexOf("ersonali") >= 0) return true;
        return false;
    }
};
