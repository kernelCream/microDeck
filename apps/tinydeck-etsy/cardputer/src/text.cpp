#include "text.h"

static void appendUtf8(String& out, uint32_t cp) {
    char buf[5] = {0};
    if (cp < 0x80) {
        buf[0] = cp;
    } else if (cp < 0x800) {
        buf[0] = 0xC0 | (cp >> 6);
        buf[1] = 0x80 | (cp & 0x3F);
    } else if (cp < 0x10000) {
        buf[0] = 0xE0 | (cp >> 12);
        buf[1] = 0x80 | ((cp >> 6) & 0x3F);
        buf[2] = 0x80 | (cp & 0x3F);
    } else {
        buf[0] = 0xF0 | (cp >> 18);
        buf[1] = 0x80 | ((cp >> 12) & 0x3F);
        buf[2] = 0x80 | ((cp >> 6) & 0x3F);
        buf[3] = 0x80 | (cp & 0x3F);
    }
    out += buf;
}

String htmlDecode(const char* s, size_t maxLen) {
    String out;
    if (!s) return out;
    out.reserve(min(strlen(s), maxLen) + 1);
    while (*s && out.length() < maxLen) {
        if (*s == '&') {
            const char* semi = strchr(s, ';');
            if (semi && semi - s <= 10) {
                String ent(s + 1, semi - s - 1);
                bool ok = true;
                if (ent == "amp") out += '&';
                else if (ent == "lt") out += '<';
                else if (ent == "gt") out += '>';
                else if (ent == "quot") out += '"';
                else if (ent == "apos") out += '\'';
                else if (ent == "nbsp") out += ' ';
                else if (ent.startsWith("#x") || ent.startsWith("#X"))
                    appendUtf8(out, strtoul(ent.c_str() + 2, nullptr, 16));
                else if (ent.startsWith("#"))
                    appendUtf8(out, strtoul(ent.c_str() + 1, nullptr, 10));
                else ok = false;
                if (ok) {
                    s = semi + 1;
                    continue;
                }
            }
        }
        if (*s != '\r') out += *s;
        s++;
    }
    // Don't leave a dangling partial UTF-8 sequence after truncation.
    while (out.length() && (out[out.length() - 1] & 0xC0) == 0x80) out.remove(out.length() - 1);
    if (out.length() && (uint8_t)out[out.length() - 1] >= 0xC0) out.remove(out.length() - 1);
    return out;
}

String fmtMoney(JsonVariantConst m) {
    if (m.isNull()) return "";
    return fmtMinor(m["amount"] | 0L, m["currency_code"] | "", m["divisor"] | 100L);
}

String fmtMinor(int64_t amount, const char* cur, long divisor) {
    if (!cur) cur = "";
    if (divisor <= 0) divisor = !strcmp(cur, "JPY") ? 1 : 100;
    const char* sym = nullptr;
    if (!strcmp(cur, "USD")) sym = "$";
    else if (!strcmp(cur, "GBP")) sym = "Â£";       // £
    else if (!strcmp(cur, "EUR")) sym = "â¬";   // €
    else if (!strcmp(cur, "CAD")) sym = "CA$";
    else if (!strcmp(cur, "AUD")) sym = "A$";
    else if (!strcmp(cur, "JPY")) sym = "Â¥";       // ¥
    int decimals = 0;
    for (long d = divisor; d > 1; d /= 10) decimals++;
    bool neg = amount < 0;
    unsigned long long a = neg ? -amount : amount;
    // thousands separators on the whole part
    char whole[24];
    snprintf(whole, sizeof whole, "%llu", a / divisor);
    String w;
    int n = strlen(whole);
    for (int i = 0; i < n; i++) {
        if (i && (n - i) % 3 == 0) w += ',';
        w += whole[i];
    }
    char buf[40];
    if (decimals == 0)
        snprintf(buf, sizeof buf, "%s%s", neg ? "-" : "", w.c_str());
    else
        snprintf(buf, sizeof buf, "%s%s.%0*llu", neg ? "-" : "", w.c_str(), decimals, a % divisor);
    if (sym) return String(sym) + buf;
    return String(buf) + " " + cur;
}

static const char* MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                               "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

String fmtDate(time_t t) {
    if (!t) return "-";
    struct tm tm;
    localtime_r(&t, &tm);
    char buf[16];
    snprintf(buf, sizeof buf, "%s %d", MONTHS[tm.tm_mon], tm.tm_mday);
    return buf;
}

String fmtDateTime(time_t t) {
    if (!t) return "-";
    struct tm tm;
    localtime_r(&t, &tm);
    char buf[32];
    snprintf(buf, sizeof buf, "%s %d %d %02d:%02d", MONTHS[tm.tm_mon], tm.tm_mday,
             tm.tm_year + 1900, tm.tm_hour, tm.tm_min);
    return buf;
}

String fmtClock(time_t t) {
    struct tm tm;
    localtime_r(&t, &tm);
    char buf[8];
    snprintf(buf, sizeof buf, "%02d:%02d", tm.tm_hour, tm.tm_min);
    return buf;
}

static time_t localMidnight(time_t t) {
    struct tm tm;
    localtime_r(&t, &tm);
    tm.tm_hour = 12;  // noon avoids DST edge cases when differencing days
    tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return mktime(&tm);
}

int daysUntil(time_t t) {
    double diff = difftime(localMidnight(t), localMidnight(time(nullptr)));
    return (int)lround(diff / 86400.0);
}

String shipByLabel(time_t shipBy, int& urgency) {
    urgency = 0;
    if (!shipBy) return "";
    int d = daysUntil(shipBy);
    if (d < 0) {
        urgency = 3;
        return "LATE " + String(-d) + "d";
    }
    if (d == 0) {
        urgency = 2;
        return "SHIP TODAY";
    }
    if (d == 1) {
        urgency = 1;
        return "by tomorrow";
    }
    if (d <= 3) urgency = 1;
    return "by " + fmtDate(shipBy);
}

String urlEncode(const String& s) {
    static const char* hex = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 3);
    for (size_t i = 0; i < s.length(); i++) {
        uint8_t c = s[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

bool timeIsSet() { return time(nullptr) > 1700000000; }

// ISO 8601 -> epoch. With a Z/offset it's absolute; without, it's the local
// time at the scan location, which we show as-is (treat as device-local).
time_t parseIso(const char* s) {
    int y, mo, d, h = 0, mi = 0, sec = 0;
    if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) < 3) return 0;
    const char* tz = s + 19;
    bool utc = strlen(s) >= 19 && (*tz == 'Z' || *tz == '+' || *tz == '-' || *tz == '.');
    if (utc && *tz == '.') {  // skip fractional seconds
        while (*tz && *tz != 'Z' && *tz != '+' && *tz != '-') tz++;
        utc = *tz != 0;
    }
    if (!utc) {
        struct tm tm = {};
        tm.tm_year = y - 1900;
        tm.tm_mon = mo - 1;
        tm.tm_mday = d;
        tm.tm_hour = h;
        tm.tm_min = mi;
        tm.tm_sec = sec;
        tm.tm_isdst = -1;
        return mktime(&tm);
    }
    // days from civil (Howard Hinnant)
    y -= mo <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long days = era * 146097L + (long)doe - 719468L;
    long t = days * 86400L + h * 3600L + mi * 60L + sec;
    if (*tz == '+' || *tz == '-') {
        int oh = 0, om = 0;
        sscanf(tz + 1, "%d:%d", &oh, &om);
        long off = oh * 3600L + om * 60L;
        t += *tz == '+' ? -off : off;
    }
    return t;
}
