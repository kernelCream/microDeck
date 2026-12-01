#include "usps.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include "certs.h"
#include "config.h"
#include "ship.h"
#include "text.h"

namespace usps {

static const char* TOKEN_URL = "https://apis.usps.com/oauth2/v3/token";
static const char* TRACK_URL = "https://apis.usps.com/tracking/v3/tracking/";

String blockedReason;
static String token;
static uint32_t tokenExpiresMs = 0;
static String tokenFor;  // consumer key the token belongs to

static String errMessage(int code, JsonDocument& d) {
    const char* m = d["error"]["message"] | (d["error_description"] | (d["error"] | ""));
    String s = "USPS HTTP " + String(code);
    if (*m) s += ": " + String(m).substring(0, 70);
    return s;
}

static bool getToken(String& err) {
    if (tokenFor != cfg.uspsKey) {
        token = "";
        blockedReason = "";
    }
    if (token.length() && (int32_t)(tokenExpiresMs - millis()) > 0) return true;
    WiFiClientSecure client;
    client.setCACert(ETSY_ROOT_CAS);
    HTTPClient http;
    http.setTimeout(15000);
    if (!http.begin(client, TOKEN_URL)) {
        err = "USPS: connect failed";
        return false;
    }
    http.addHeader("Content-Type", "application/json");
    JsonDocument req;
    req["client_id"] = cfg.uspsKey;
    req["client_secret"] = cfg.uspsSecret;
    req["grant_type"] = "client_credentials";
    String body;
    serializeJson(req, body);
    int code = http.POST(body);
    String resp = code > 0 ? http.getString() : "";
    http.end();
    JsonDocument d;
    deserializeJson(d, resp);
    if (code != 200) {
        err = code < 0 ? "USPS: " + HTTPClient::errorToString(code) : errMessage(code, d);
        if (code == 400 || code == 401 || code == 403) blockedReason = "USPS login refused - check key/secret";
        return false;
    }
    token = d["access_token"] | "";
    // expires_in sometimes arrives as a string
    long expires = d["expires_in"].is<const char*>() ? atol(d["expires_in"] | "0") : (d["expires_in"] | 0L);
    if (expires <= 0) expires = 3600;
    tokenExpiresMs = millis() + (uint32_t)max(60L, expires - 300) * 1000;
    tokenFor = cfg.uspsKey;
    String scope = d["scope"] | "";
    Serial.println("USPS token ok, scope: " + scope);
    if (!token.length()) {
        err = "USPS: empty token";
        return false;
    }
    return true;
}

static uint8_t classify(String s) {
    s.toLowerCase();
    if (s.indexOf("out for delivery") >= 0) return SS_OFD;
    if (s.indexOf("undeliverable") >= 0 || s.indexOf("return to sender") >= 0 || s.indexOf("returned") >= 0 ||
        s.indexOf("attempt") >= 0 || s.indexOf("notice left") >= 0 || s.indexOf("alert") >= 0 ||
        s.indexOf("held") >= 0 || s.indexOf("available for pickup") >= 0 || s.indexOf("refused") >= 0 ||
        s.indexOf("exception") >= 0 || s.indexOf("damaged") >= 0)
        return SS_ALERT;
    if (s.indexOf("delivered") >= 0) return SS_DELIVERED;
    if (s.indexOf("pre-shipment") >= 0 || s.indexOf("pre shipment") >= 0 || s.indexOf("label created") >= 0 ||
        s.indexOf("awaiting item") >= 0 || s.indexOf("shipping label") >= 0 || s.indexOf("pre-transit") >= 0)
        return SS_PRE;
    return SS_TRANSIT;
}

static String stripTags(const char* s) {
    String out;
    bool in = false;
    for (; s && *s; s++) {
        if (*s == '<') in = true;
        else if (*s == '>') in = false;
        else if (!in) out += *s;
    }
    return htmlDecode(out.c_str(), 120);
}

Result track(const String& number, Track& t, String& err) {
    if (!cfg.hasUsps()) {
        err = "USPS not configured";
        return FAILED;
    }
    if (blockedReason.length() && tokenFor == cfg.uspsKey) {
        err = blockedReason;
        return DENIED;
    }
    if (!getToken(err)) return blockedReason.length() ? DENIED : FAILED;

    String num = number;
    num.replace(" ", "");
    WiFiClientSecure client;
    client.setCACert(ETSY_ROOT_CAS);
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(20000);
    if (!http.begin(client, String(TRACK_URL) + urlEncode(num) + "?expand=DETAIL")) {
        err = "USPS: connect failed";
        return FAILED;
    }
    http.addHeader("Authorization", "Bearer " + token);
    http.addHeader("Accept", "application/json");
    int code = http.GET();

    JsonDocument filter;
    filter["statusCategory"] = true;
    filter["status"] = true;
    filter["statusSummary"] = true;
    filter["error"]["message"] = true;
    filter["error"]["code"] = true;
    JsonObject ev = filter["trackingEvents"][0].to<JsonObject>();
    for (const char* k : {"eventType", "eventTimestamp", "eventCity", "eventState"}) ev[k] = true;
    JsonDocument d;
    if (code > 0) deserializeJson(d, http.getStream(), DeserializationOption::Filter(filter));
    http.end();

    if (code == 401 || code == 403) {
        if (code == 401) token = "";
        err = errMessage(code, d);
        blockedReason = "USPS denied tracking access (HTTP " + String(code) + ")";
        return DENIED;
    }
    if (code == 429) {
        err = "USPS rate limit";
        return RATE_LIMITED;
    }
    if (code == 404 || code == 400) {
        err = errMessage(code, d);
        return NOT_FOUND;
    }
    if (code != 200) {
        err = code < 0 ? "USPS: " + HTTPClient::errorToString(code) : errMessage(code, d);
        return FAILED;
    }

    String cat = d["statusCategory"] | "";
    String status = stripTags(d["status"] | "");
    JsonObjectConst e0 = d["trackingEvents"][0];
    String evType = stripTags(e0["eventType"] | "");
    if (!cat.length() && !status.length() && !evType.length()) {
        err = "USPS: no tracking info yet";
        return NOT_FOUND;
    }
    t.text = evType.length() ? evType : status.length() ? status : cat;
    t.state = classify(cat + " | " + status + " | " + evType);
    String city = e0["eventCity"] | "", st = e0["eventState"] | "";
    t.where = city.length() && st.length() ? city + ", " + st : city + st;
    t.eventAt = parseIso(e0["eventTimestamp"] | "");
    return OK;
}

bool isUsps(const char* carrier, const char* tracking) {
    String c = carrier;
    c.toLowerCase();
    if (c.indexOf("usps") >= 0 || c.indexOf("postal") >= 0) return true;
    if (c.length()) return false;
    // No carrier given: USPS numbers are 20-22+ digits starting with 9.
    size_t n = strlen(tracking);
    return n >= 20 && tracking[0] == '9';
}

}  // namespace usps
