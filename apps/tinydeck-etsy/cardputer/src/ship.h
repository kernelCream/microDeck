#pragma once
#include <Arduino.h>

// Delivery state of a shipped order. Etsy only says delivered / not delivered;
// USPS tracking (when configured) refines "not delivered" into the rest.
enum ShipState : uint8_t {
    SS_UNKNOWN = 0,
    SS_SHIPPED,    // shipped, not delivered, no carrier detail
    SS_PRE,        // label created, USPS hasn't scanned it yet
    SS_TRANSIT,
    SS_OFD,        // out for delivery
    SS_DELIVERED,
    SS_ALERT,      // delivery attempt, return to sender, held, ...
    SS_DIGITAL,    // digital-only order, nothing to deliver
};

const char* shipStateLabel(uint8_t s);

enum ShipFlags : uint8_t {
    SF_GIFT = 1,
    SF_MSG = 2,
    SF_PERS = 4,
    SF_DIGITAL = 8,  // every item is a digital download
    SF_BLACK = 16,   // an item's Color variation is black
    SF_PURPLE = 32,  // ... or purple
};

// One shipped order as kept in the list (fixed size so it can live in a file on
// the SD card). The full order is cached separately and loaded on demand.
struct ShipRow {
    uint64_t id;
    uint32_t created;
    uint32_t shippedAt;
    uint32_t checkedAt;  // last USPS lookup
    uint32_t eventAt;    // time of the latest USPS event (or delivery)
    char buyer[26];
    char total[14];
    char item[34];      // first item title
    char carrier[14];
    char tracking[36];
    char trackText[40];  // latest carrier status line
    char where[24];      // where that happened, "MEMPHIS, TN"
    uint16_t items;
    uint8_t flags;
    uint8_t state;
};

// A payout from Etsy to the seller's bank (a "disbursement" ledger entry).
struct Payout {
    uint64_t entryId;
    uint32_t created;
    int32_t amount;  // minor units, sign as Etsy reports it
    char cur[4];
    uint8_t returned;  // the bank sent it back
    uint8_t pad[3];
};

void copyStr(char* dst, size_t n, const String& src);
