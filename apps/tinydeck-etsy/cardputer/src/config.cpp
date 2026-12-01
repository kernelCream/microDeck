#include "config.h"
#include <Preferences.h>

Config cfg;
static Preferences prefs;
static const char* NS = "etsy";

void configLoad() {
    prefs.begin(NS, true);
    cfg.wifiSsid     = prefs.getString("wifi_ssid", "");
    cfg.wifiPass     = prefs.getString("wifi_pass", "");
    cfg.apiKey       = prefs.getString("api_key", "");
    cfg.apiSecret    = prefs.getString("api_secret", "");
    cfg.refreshToken = prefs.getString("refresh", "");
    cfg.shopId       = prefs.getString("shop_id", "");
    cfg.shopName     = prefs.getString("shop_name", "");
    cfg.uspsKey      = prefs.isKey("usps_key") ? prefs.getString("usps_key", "") : "";
    cfg.uspsSecret   = prefs.isKey("usps_secret") ? prefs.getString("usps_secret", "") : "";
    cfg.igToken      = prefs.isKey("ig_token") ? prefs.getString("ig_token", "") : "";
    cfg.igUserId     = prefs.isKey("ig_user") ? prefs.getString("ig_user", "") : "";
    cfg.igTokenAt    = prefs.isKey("ig_token_at") ? prefs.getULong("ig_token_at", 0) : 0;
    cfg.tz           = prefs.getString("tz", "UTC0");
    cfg.brightness   = prefs.getUChar("bright", 120);
    prefs.end();
}

void configSave() {
    prefs.begin(NS, false);
    prefs.putString("wifi_ssid", cfg.wifiSsid);
    prefs.putString("wifi_pass", cfg.wifiPass);
    prefs.putString("api_key", cfg.apiKey);
    prefs.putString("api_secret", cfg.apiSecret);
    prefs.putString("refresh", cfg.refreshToken);
    prefs.putString("shop_id", cfg.shopId);
    prefs.putString("shop_name", cfg.shopName);
    prefs.putString("usps_key", cfg.uspsKey);
    prefs.putString("usps_secret", cfg.uspsSecret);
    prefs.putString("ig_token", cfg.igToken);
    prefs.putString("ig_user", cfg.igUserId);
    prefs.putULong("ig_token_at", cfg.igTokenAt);
    prefs.putString("tz", cfg.tz);
    prefs.putUChar("bright", cfg.brightness);
    prefs.end();
}

void configSaveRefreshToken(const String& token) {
    if (token == cfg.refreshToken) return;  // avoid needless flash writes
    cfg.refreshToken = token;
    prefs.begin(NS, false);
    prefs.putString("refresh", token);
    prefs.end();
}

void configSaveIgToken(const String& token, uint32_t issuedAt) {
    cfg.igToken = token;
    cfg.igTokenAt = issuedAt;
    prefs.begin(NS, false);
    prefs.putString("ig_token", token);
    prefs.putULong("ig_token_at", issuedAt);
    prefs.end();
}

void configClear() {
    prefs.begin(NS, false);
    prefs.clear();
    prefs.end();
    cfg = Config();
}
