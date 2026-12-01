// The weather on the Home screen: Open-Meteo (free, no key), plain HTTP over a raw socket, read by hand.
// Nothing leaves the TinyDeck but the city you type (to find it) and its coordinates (for the forecast).
#include "weather.h"
#include "app.h"
#include "net.h"
#include "nvs.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

namespace weather {

struct Saved {
    uint8_t version;
    uint8_t fahrenheit;
    char city[20];
    float lat, lon;
};
static Saved s_cfg;
static Weather s_wx;              // what Home shows (copied into the status)
static char s_ask[48];            // a city to look up (the task does it)
static volatile bool s_ask_pending, s_refresh;
static int64_t s_next_us;         // when to fetch again
static char s_buf[3072];
static char s_msg[48];             // a message for the main loop to show (toasts aren't for other tasks)
static volatile int s_msg_kind = -1;
static void say(int kind, const char *m) { snprintf(s_msg, sizeof s_msg, "%s", m); s_msg_kind = kind; }

static void load()
{
    nvs_handle_t h;
    memset(&s_cfg, 0, sizeof s_cfg);
    if (nvs_open("tdk", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_cfg;
    if (nvs_get_blob(h, "wx", &s_cfg, &n) != ESP_OK || n != sizeof s_cfg || s_cfg.version != 1) memset(&s_cfg, 0, sizeof s_cfg);
    nvs_close(h);
}
static void save()
{
    nvs_handle_t h;
    s_cfg.version = 1;
    if (nvs_open("tdk", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "wx", &s_cfg, sizeof s_cfg);
    nvs_commit(h);
    nvs_close(h);
}

// GET http://host/path; the body (no headers) into s_buf. Returns its length, or -1.
static int http_get(const char *host, const char *path)
{
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) return -1;
    int s = socket(res->ai_family, res->ai_socktype, 0);
    if (s < 0) { freeaddrinfo(res); return -1; }
    struct timeval tv = {8, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int ok = connect(s, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (ok != 0) { close(s); return -1; }
    char req[320];
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: TinyDeck\r\nConnection: close\r\n\r\n", path, host);
    if (send(s, req, n, 0) != n) { close(s); return -1; }
    int len = 0;
    for (;;) {
        int r = recv(s, s_buf + len, sizeof s_buf - 1 - len, 0);
        if (r <= 0) break;
        len += r;
        if (len >= (int)sizeof s_buf - 1) break;
    }
    close(s);
    s_buf[len] = 0;
    if (strncmp(s_buf, "HTTP/1.", 7) || atoi(s_buf + 9) != 200) return -1;
    char *body = strstr(s_buf, "\r\n\r\n");
    if (!body) return -1;
    body += 4;
    len -= (int)(body - s_buf);
    memmove(s_buf, body, len + 1);
    return len;
}

// the number after "key": inside [from ..], or NAN
static float num_after(const char *from, const char *key)
{
    if (!from) return NAN;
    char k[48];
    snprintf(k, sizeof k, "\"%s\":", key);
    const char *p = strstr(from, k);
    if (!p) return NAN;
    p += strlen(k);
    while (*p == ' ' || *p == '[') p++;
    if (*p != '-' && (*p < '0' || *p > '9')) return NAN;
    return strtof(p, nullptr);
}

// a city's name as the screens can draw it (ASCII): accented Latin letters lose their accents
static void ascii_name(char *o, int n, const char *s)
{
    static const char LAT[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    int k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && *p != '"' && k < n - 1; p++) {
        if (*p < 0x80) o[k++] = (char)*p;
        else if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) { o[k++] = LAT[p[1] - 0x80]; p++; }
        else if (*p >= 0xC0) { while ((p[1] & 0xC0) == 0x80) p++; }   // anything else: left out
    }
    o[k] = 0;
}

static bool geocode(const char *name)
{
    char q[160] = "/v1/search?count=1&language=en&format=json&name=";
    int k = strlen(q);
    for (const unsigned char *p = (const unsigned char *)name; *p && k < (int)sizeof q - 4; p++) {
        if (isalnum(*p) || *p == '-' || *p == '.') q[k++] = (char)*p;
        else k += snprintf(q + k, 4, "%%%02X", *p);
    }
    q[k] = 0;
    if (http_get("geocoding-api.open-meteo.com", q) <= 0) return false;
    const char *r = strstr(s_buf, "\"results\"");
    if (!r) return false;
    const char *nm = strstr(r, "\"name\":\"");
    float la = num_after(r, "latitude"), lo = num_after(r, "longitude");
    if (!nm || isnan(la) || isnan(lo)) return false;
    ascii_name(s_cfg.city, sizeof s_cfg.city, nm + 8);
    s_cfg.lat = la;
    s_cfg.lon = lo;
    save();
    return true;
}

static bool forecast()
{
    char q[256];
    snprintf(q, sizeof q, "/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code,is_day"
                          "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1&timezone=auto", s_cfg.lat, s_cfg.lon);
    if (http_get("api.open-meteo.com", q) <= 0) return false;
    const char *cur = strstr(s_buf, "\"current\":{"), *day = strstr(s_buf, "\"daily\":{");
    float t = num_after(cur, "temperature_2m"), c = num_after(cur, "weather_code"), d = num_after(cur, "is_day");
    float hi = num_after(day, "temperature_2m_max"), lo = num_after(day, "temperature_2m_min");
    if (isnan(t) || isnan(c)) return false;
    s_wx.t10 = (int16_t)lrintf(t * 10);
    s_wx.code = (uint8_t)c;
    s_wx.is_day = isnan(d) ? 1 : (uint8_t)d;
    s_wx.hi10 = isnan(hi) ? s_wx.t10 : (int16_t)lrintf(hi * 10);
    s_wx.lo10 = isnan(lo) ? s_wx.t10 : (int16_t)lrintf(lo * 10);
    return true;
}

static void task(void *)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!net::connected()) continue;
        if (s_ask_pending) {
            s_ask_pending = false;
            s_wx.state = WX_LOADING;
            if (geocode(s_ask)) {
                strcpy(s_wx.city, s_cfg.city);
                s_refresh = true;
                char b[48];
                snprintf(b, sizeof b, "Weather for %s", s_cfg.city);
                say(1, b);
            } else {
                s_wx.state = s_cfg.city[0] ? WX_ERROR : WX_UNSET;
                say(2, "Couldn't find that place");
                continue;
            }
        }
        if (!s_cfg.city[0]) { s_wx.state = WX_UNSET; continue; }
        int64_t now = esp_timer_get_time();
        if (!s_refresh && now < s_next_us) continue;
        s_refresh = false;
        if (s_wx.state != WX_OK) s_wx.state = WX_LOADING;
        bool ok = forecast();
        if (ok) s_wx.state = WX_OK;
        else if (s_wx.state != WX_OK) s_wx.state = WX_ERROR;   // an old reading is better than none
        s_next_us = now + (ok ? 15LL * 60 : 60LL) * 1000000;   // every 15 minutes; a minute after a failure
    }
}

void start()
{
    load();
    memset(&s_wx, 0, sizeof s_wx);
    strcpy(s_wx.city, s_cfg.city);
    s_wx.state = s_cfg.city[0] ? WX_LOADING : WX_UNSET;
    s_refresh = true;
    xTaskCreatePinnedToCore(task, "weather", 4096, nullptr, 2, nullptr, 0);
}
void set_city(const char *name)
{
    snprintf(s_ask, sizeof s_ask, "%s", name);
    s_ask_pending = true;
    if (!net::connected()) toast(0, "Will look it up once Wi-Fi is on", 2.5f);
}
void clear()
{
    memset(&s_cfg, 0, sizeof s_cfg);
    save();
    s_wx.state = WX_UNSET;
    s_wx.city[0] = 0;
}
const char *city() { return s_cfg.city; }
bool fahrenheit() { return s_cfg.fahrenheit; }
void set_fahrenheit(bool f) { s_cfg.fahrenheit = f; save(); }
void fill(Weather &w)
{
    w = s_wx;
    w.fahrenheit = s_cfg.fahrenheit;
    if (s_msg_kind >= 0) { toast(s_msg_kind, s_msg, 2.5f); s_msg_kind = -1; }
}

}  // namespace weather
