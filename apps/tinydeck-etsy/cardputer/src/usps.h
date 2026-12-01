#pragma once
#include <Arduino.h>

// USPS APIs v3 tracking (optional; needs a consumer key/secret from
// developers.usps.com). New apps get about 60 calls an hour, so callers
// must pace lookups.
namespace usps {

struct Track {
    uint8_t state = 0;  // ShipState
    String text;        // latest status line, e.g. "Arrived at USPS Regional Facility"
    String where;       // "MEMPHIS, TN"
    time_t eventAt = 0;
};

enum Result { OK, NOT_FOUND, DENIED, RATE_LIMITED, FAILED };

Result track(const String& number, Track& t, String& err);

// Does this look like a USPS shipment?
bool isUsps(const char* carrier, const char* tracking);

// Set when USPS refused our credentials or tracking access; cleared on new keys/reboot.
extern String blockedReason;

}  // namespace usps
