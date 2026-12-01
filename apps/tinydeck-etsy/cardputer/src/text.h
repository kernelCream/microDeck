#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>

// Decode the HTML entities Etsy leaves in titles and messages (&#39; &amp; ...).
String htmlDecode(const char* s, size_t maxLen = 600);

// Format an Etsy Money object ({amount, divisor, currency_code}).
String fmtMoney(JsonVariantConst m);
// Format minor units (cents) of a currency; divisor 0 = the currency's usual one.
String fmtMinor(int64_t amount, const char* cur, long divisor = 0);

String fmtDate(time_t t);      // "Nov 18"
String fmtDateTime(time_t t);  // "Nov 18 2026 14:05"
String fmtClock(time_t t);     // "14:05"

// Calendar days from today until t, in local time (negative = past).
int daysUntil(time_t t);

// Human ship-by label and urgency (0 = fine, 1 = soon, 2 = today, 3 = late).
String shipByLabel(time_t shipBy, int& urgency);

String urlEncode(const String& s);

// ISO 8601 -> epoch. With a Z/offset it's absolute; without, it's treated as
// device-local time.
time_t parseIso(const char* s);
bool timeIsSet();
