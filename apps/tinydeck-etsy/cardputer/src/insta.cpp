#include "insta.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include "app.h"
#include "certs.h"
#include "config.h"
#include "store.h"
#include "text.h"

namespace insta {

const char* const METRIC_LABELS[M_COUNT] = {"Reach",    "Views",  "Accounts engaged", "Interactions", "Likes",
                                            "Comments", "Shares", "Saves",            "Link taps"};
static const char* const METRIC_API[M_COUNT] = {"reach", "views",  "accounts_engaged", "total_interactions", "likes",
                                                "comments", "shares", "saves", "profile_links_taps"};

static const long DAY = 86400;
static const uint32_t PROFILE_MS = 10 * 60 * 1000;
static const uint32_t INSIGHTS_MS = 30 * 60 * 1000;
static const uint32_t POSTS_MS = 30 * 60 * 1000;
static const uint32_t GAP_MS = 3000;
static const long REFRESH_AFTER_S = 5 * DAY;  // Instagram-login tokens last 60 days
static const int POSTS = 6;
static const size_t HISTORY_DAYS = 45;

static uint32_t nextMs = 0, profileNextMs = 0, insightsNextMs = 0, postsNextMs = 0, refreshNextMs = 0;
static uint16_t badMetrics = 0;  // metrics this account/API version refused
static String blocked;           // token rejected; set until new settings or a reboot

// Follower count per local day: first and last reading.
struct DayCount {
    time_t day;
    long first, last;
};
static std::vector<DayCount> history;

bool configured() { return cfg.hasInstagram(); }

static bool igLogin() { return cfg.igToken.startsWith("IG"); }
static String host() { return igLogin() ? "https://graph.instagram.com" : "https://graph.facebook.com"; }

static time_t localMidnight(time_t t) {
    struct tm tm;
    localtime_r(&t, &tm);
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return mktime(&tm);
}

// GET a Graph API path. `filter` is extended to keep the error object.
static bool apiGet(const String& path, JsonDocument& filter, JsonDocument& doc, String& err, int* fbCode = nullptr) {
    filter["error"]["message"] = true;
    filter["error"]["code"] = true;
    WiFiClientSecure client;
    client.setCACert(ETSY_ROOT_CAS);
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(20000);
    if (!http.begin(client, host() + path)) {
        err = "connect failed";
        return false;
    }
    http.addHeader("Authorization", "Bearer " + cfg.igToken);
    int code = http.GET();
    if (code <= 0) {
        err = HTTPClient::errorToString(code);
        http.end();
        return false;
    }
    DeserializationError e = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (code != 200 || doc["error"].is<JsonObject>()) {
        int c = doc["error"]["code"] | 0;
        if (fbCode) *fbCode = c;
        String m = doc["error"]["message"] | "";
        err = "HTTP " + String(code) + (m.length() ? ": " + m.substring(0, 80) : "");
        if (c == 190) blocked = "Instagram login expired or was removed - run etsy_setup.py --instagram";
        return false;
    }
    if (e) {
        err = String("bad response: ") + e.c_str();
        return false;
    }
    return true;
}

// ---------- follower history ----------

static void saveHistory() {
    JsonDocument d;
    JsonArray a = d["days"].to<JsonArray>();
    for (const DayCount& h : history) {
        JsonArray r = a.add<JsonArray>();
        r.add((long)h.day);
        r.add(h.first);
        r.add(h.last);
    }
    d["user"] = cfg.igUserId;
    store::writeJson("insta.json", d);
}

void begin() {
    history.clear();
    blocked = "";
    JsonDocument d;
    if (store::readJson("insta.json", d) && cfg.igUserId == (d["user"] | "")) {
        for (JsonArrayConst r : d["days"].as<JsonArrayConst>())
            history.push_back({(time_t)(r[0] | 0L), r[1] | 0L, r[2] | 0L});
    }
    nextMs = millis() + 15000;
    profileNextMs = insightsNextMs = postsNextMs = refreshNextMs = 0;
}

static void recordFollowers(long n) {
    Stats& s = app.ig;
    time_t now = time(nullptr);
    time_t today = localMidnight(now);
    if (history.empty() || history.back().day != today) {
        history.push_back({today, n, n});
        while (history.size() > HISTORY_DAYS) history.erase(history.begin());
    } else {
        history.back().last = n;
    }
    saveHistory();

    // Today: against the last reading before midnight (or this morning's first).
    long base = history.back().first;
    if (history.size() >= 2 && history[history.size() - 2].day >= today - 2 * DAY) base = history[history.size() - 2].last;
    s.gainedToday = n - base;
    // 7 days: the last reading on or before a week ago, else the oldest we have.
    time_t weekAgo = today - 7 * DAY;
    const DayCount* w = nullptr;
    for (const DayCount& h : history)
        if (h.day <= weekAgo) w = &h;
    s.gainedWeek = n - (w ? w->last : history.front().first);
    s.countingSince = w ? 0 : history.front().day;
    s.haveGained = true;
}

// ---------- fetches ----------

static bool fetchProfile(String& err) {
    JsonDocument filter;
    for (const char* k : {"username", "name", "followers_count", "follows_count", "media_count"}) filter[k] = true;
    JsonDocument doc;
    if (!apiGet("/" + cfg.igUserId + "?fields=username,name,followers_count,follows_count,media_count", filter, doc,
                err))
        return false;
    Stats& s = app.ig;
    s.username = doc["username"] | "";
    s.name = doc["name"] | "";
    s.followers = doc["followers_count"] | -1L;
    s.follows = doc["follows_count"] | -1L;
    s.media = doc["media_count"] | -1L;
    s.profileAt = time(nullptr);
    if (s.followers >= 0) recordFollowers(s.followers);
    return true;
}

// Account insights totals for [since, until]. Asks for everything at once;
// if Instagram refuses, asks one metric at a time and remembers the refusals.
static bool fetchTotals(time_t since, time_t until, long out[M_COUNT], String& err) {
    for (int i = 0; i < M_COUNT; i++) out[i] = -1;
    auto query = [&](const String& metrics, String& e, int* code) {
        JsonDocument filter;
        JsonObject f = filter["data"][0].to<JsonObject>();
        f["name"] = true;
        f["total_value"]["value"] = true;
        JsonDocument doc;
        String path = "/" + cfg.igUserId + "/insights?metric=" + metrics +
                      "&period=day&metric_type=total_value&since=" + String((long)since) +
                      "&until=" + String((long)until);
        if (!apiGet(path, filter, doc, e, code)) return false;
        for (JsonObjectConst m : doc["data"].as<JsonArrayConst>()) {
            const char* name = m["name"] | "";
            for (int i = 0; i < M_COUNT; i++)
                if (!strcmp(name, METRIC_API[i])) out[i] = m["total_value"]["value"] | 0L;
        }
        return true;
    };
    String all;
    for (int i = 0; i < M_COUNT; i++)
        if (!(badMetrics & (1 << i))) all += String(all.length() ? "," : "") + METRIC_API[i];
    if (!all.length()) return true;
    int code = 0;
    if (query(all, err, &code)) return true;
    if (blocked.length() || code == 0 || code == 190) return false;  // network/token trouble, not a metric
    bool any = false;
    for (int i = 0; i < M_COUNT; i++) {
        if (badMetrics & (1 << i)) continue;
        String e;
        int c = 0;
        if (query(METRIC_API[i], e, &c)) any = true;
        else if (c == 100) {
            badMetrics |= 1 << i;
            Serial.println("instagram: no metric " + String(METRIC_API[i]) + " (" + e + ")");
        } else {
            err = e;
            return false;
        }
    }
    if (!any) err = "insights refused: " + err;
    return any;
}

static bool fetchInsights(String& err) {
    time_t now = time(nullptr);
    Stats& s = app.ig;
    time_t midnight = localMidnight(now);
    long today[M_COUNT], week[M_COUNT];
    if (!fetchTotals(now - 7 * DAY, now, week, err)) return false;
    if (now - midnight >= 600) {
        if (!fetchTotals(midnight, now, today, err)) return false;
    } else {
        for (int i = 0; i < M_COUNT; i++) today[i] = week[i] >= 0 ? 0 : -1;
    }
    memcpy(s.today, today, sizeof today);
    memcpy(s.week, week, sizeof week);
    s.insightsAt = now;
    return true;
}

// First line of a caption, without characters the screen font can't draw.
static String captionLine(const char* c) {
    String out;
    for (const uint8_t* p = (const uint8_t*)c; *p && out.length() < 110; p++) {
        if (*p == '\n' || *p == '\r') {
            if (out.length()) break;
            continue;
        }
        if (*p >= 0xF0) {  // 4-byte UTF-8 (emoji): skip it
            p += 3;
            if (!p[0]) break;
            continue;
        }
        out += (char)*p;
    }
    out.trim();
    return out;
}

static bool fetchPosts(String& err) {
    JsonDocument filter;
    JsonObject f = filter["data"][0].to<JsonObject>();
    for (const char* k : {"caption", "media_type", "timestamp", "like_count", "comments_count"}) f[k] = true;
    JsonDocument doc;
    if (!apiGet("/" + cfg.igUserId + "/media?fields=caption,media_type,timestamp,like_count,comments_count&limit=" +
                    String(POSTS),
                filter, doc, err))
        return false;
    std::vector<Post> posts;
    for (JsonObjectConst m : doc["data"].as<JsonArrayConst>()) {
        Post p;
        p.caption = captionLine(m["caption"] | "");
        p.type = m["media_type"] | "";
        p.at = parseIso(m["timestamp"] | "");
        p.likes = m["like_count"] | -1L;
        p.comments = m["comments_count"] | -1L;
        posts.push_back(std::move(p));
    }
    app.ig.posts.swap(posts);
    app.ig.postsAt = time(nullptr);
    return true;
}

// Instagram-login tokens expire 60 days after they were issued or last
// refreshed; refresh every few days. Facebook/system-user tokens aren't touched.
static bool refreshToken(String& err) {
    WiFiClientSecure client;
    client.setCACert(ETSY_ROOT_CAS);
    HTTPClient http;
    http.setTimeout(20000);
    if (!http.begin(client, "https://graph.instagram.com/refresh_access_token?grant_type=ig_refresh_token&access_token=" +
                                urlEncode(cfg.igToken))) {
        err = "connect failed";
        return false;
    }
    int code = http.GET();
    String body = code > 0 ? http.getString() : "";
    http.end();
    JsonDocument d;
    deserializeJson(d, body);
    String tok = d["access_token"] | "";
    if (code != 200 || !tok.length()) {
        String m = d["error"]["message"] | "";
        err = code < 0 ? HTTPClient::errorToString(code) : "HTTP " + String(code) + (m.length() ? ": " + m : "");
        return false;
    }
    configSaveIgToken(tok, time(nullptr));
    Serial.println("instagram: token refreshed");
    return true;
}

static bool due(uint32_t at) { return (int32_t)(millis() - at) >= 0; }

bool step() {
    Stats& s = app.ig;
    if (!configured() || WiFi.status() != WL_CONNECTED || !timeIsSet() || !due(nextMs)) return false;
    nextMs = millis() + GAP_MS;
    if (blocked.length()) {
        if (s.error != blocked) {
            s.error = blocked;
            return true;
        }
        return false;
    }
    String err;
    bool ok;
    if (igLogin() && due(refreshNextMs) && (!cfg.igTokenAt || time(nullptr) - (time_t)cfg.igTokenAt > REFRESH_AFTER_S)) {
        if (!cfg.igTokenAt) {  // unknown age: start counting now
            configSaveIgToken(cfg.igToken, time(nullptr));
            return false;
        }
        refreshNextMs = millis() + 6 * 3600 * 1000UL;
        ok = refreshToken(err);
        if (!ok) Serial.println("instagram refresh: " + err);
        return false;  // not visible; keep the old token on failure
    } else if (due(profileNextMs)) {
        ok = fetchProfile(err);
        profileNextMs = millis() + (ok ? PROFILE_MS : 2 * 60 * 1000UL);
    } else if (due(insightsNextMs)) {
        ok = fetchInsights(err);
        insightsNextMs = millis() + (ok ? INSIGHTS_MS : 5 * 60 * 1000UL);
    } else if (due(postsNextMs)) {
        ok = fetchPosts(err);
        postsNextMs = millis() + (ok ? POSTS_MS : 5 * 60 * 1000UL);
    } else {
        return false;
    }
    if (ok) {
        s.error = "";
    } else {
        s.error = blocked.length() ? blocked : err;
        Serial.println("instagram: " + err);
    }
    return true;
}

void refreshNow() {
    blocked = "";
    badMetrics = 0;
    app.ig.error = "";
    nextMs = profileNextMs = insightsNextMs = postsNextMs = millis();
}

String probe() {
    String err;
    if (!configured()) return "ERR not configured";
    if (!fetchProfile(err)) return "ERR " + err;
    const Stats& s = app.ig;
    return "OK @" + s.username + " followers=" + String(s.followers) + " follows=" + String(s.follows) +
           " media=" + String(s.media) + " host=" + host();
}

}  // namespace insta
