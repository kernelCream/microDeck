#pragma once
#include <Arduino.h>

// Persistent settings, stored in NVS (namespace "etsy").
struct Config {
    String wifiSsid;
    String wifiPass;
    String apiKey;        // Etsy app keystring (also the OAuth client_id)
    String apiSecret;     // Etsy app shared secret
    String refreshToken;  // OAuth refresh token, rotated on every refresh
    String shopId;
    String shopName;
    String uspsKey;       // USPS APIs consumer key (optional, enables tracking)
    String uspsSecret;
    String igToken;       // Instagram / Meta Graph API access token (optional)
    String igUserId;      // Instagram professional account id
    uint32_t igTokenAt = 0;  // when igToken was issued or last refreshed (0 = unknown)
    String tz = "UTC0";   // POSIX TZ string
    uint8_t brightness = 120;

    bool hasInstagram() const { return igToken.length() && igUserId.length(); }
    bool hasUsps() const { return uspsKey.length() && uspsSecret.length(); }
    bool hasWifi() const { return wifiSsid.length() > 0; }
    bool hasEtsy() const {
        return apiKey.length() && apiSecret.length() && refreshToken.length() && shopId.length();
    }
};

extern Config cfg;

void configLoad();
void configSave();
void configSaveRefreshToken(const String& token);
void configSaveIgToken(const String& token, uint32_t issuedAt);
void configClear();
