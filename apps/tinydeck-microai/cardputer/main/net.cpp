#include "net.h"
#include "cfg.h"
#include "ai_link.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "net";

// ================================================================ Wi-Fi
namespace net {

static EventGroupHandle_t s_ev;
static const int GOT_IP = 1, LOST = 2;
static volatile bool s_online;
static volatile uint8_t s_phase = AP_OFFLINE;
static char s_status[64] = "Starting Wi-Fi";
static char s_ssid[33];
static volatile bool s_retry;

struct Saved { char ssid[33]; char pass[65]; };   // TinyDeck Home's "wifi"/"nets": newest first

static int saved(Saved *out, int max)
{
    int k = 0;
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof(Saved) * (max - 1);
        if (nvs_get_blob(h, "nets", out, &n) == ESP_OK) k = (int)(n / sizeof(Saved));
        nvs_close(h);
    }
    if (cfg::C.wifi_ssid[0] && k < max) {
        snprintf(out[k].ssid, sizeof out[k].ssid, "%s", cfg::C.wifi_ssid);
        snprintf(out[k].pass, sizeof out[k].pass, "%s", cfg::C.wifi_pass);
        k++;
    }
    return k;
}

static void set_status(uint8_t ph, const char *fmt, const char *arg = "")
{
    s_phase = ph;
    snprintf(s_status, sizeof s_status, fmt, arg);
}

static void on_event(void *, esp_event_base_t base, int32_t id, void *)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        bool was = s_online;
        s_online = false;
        xEventGroupSetBits(s_ev, LOST);
        if (was) set_status(AP_JOINING, "Wi-Fi lost: joining again");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_online = true;
        xEventGroupSetBits(s_ev, GOT_IP);
        if (!esp_sntp_enabled()) {
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
        }
    }
}

static void task(void *)
{
    for (;;) {
        if (s_online) {
            if (s_phase != AP_READY) set_status(AP_READY, "On %s", s_ssid);
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        Saved nets[7];
        int k = saved(nets, 7);
        if (k == 0) {
            set_status(AP_OFFLINE, "No Wi-Fi saved: join one in microDeck Home");
            for (int i = 0; i < 50 && !s_retry; i++) vTaskDelay(pdMS_TO_TICKS(100));
            s_retry = false;
            continue;
        }
        set_status(AP_JOINING, "Looking for Wi-Fi");
        // the strongest saved network in range
        wifi_scan_config_t sc = {};
        int best = -1, best_rssi = -127;
        if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
            uint16_t n = 0;
            esp_wifi_scan_get_ap_num(&n);
            if (n > 30) n = 30;
            wifi_ap_record_t *r = (wifi_ap_record_t *)calloc(n ? n : 1, sizeof *r);
            if (r && esp_wifi_scan_get_ap_records(&n, r) == ESP_OK)
                for (int i = 0; i < n; i++)
                    for (int j = 0; j < k; j++)
                        if (!strcmp((char *)r[i].ssid, nets[j].ssid) && r[i].rssi > best_rssi) best = j, best_rssi = r[i].rssi;
            free(r);
        }
        if (best < 0) {
            set_status(AP_OFFLINE, "No saved Wi-Fi in range");
            for (int i = 0; i < 80 && !s_retry; i++) vTaskDelay(pdMS_TO_TICKS(100));
            s_retry = false;
            continue;
        }
        snprintf(s_ssid, sizeof s_ssid, "%s", nets[best].ssid);
        set_status(AP_JOINING, "Joining %s", s_ssid);
        wifi_config_t wc = {};
        memcpy(wc.sta.ssid, nets[best].ssid, sizeof wc.sta.ssid);
        memcpy(wc.sta.password, nets[best].pass, sizeof wc.sta.password);
        wc.sta.threshold.authmode = nets[best].pass[0] ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
        wc.sta.pmf_cfg.capable = true;
        esp_wifi_disconnect();
        esp_wifi_set_config(WIFI_IF_STA, &wc);
        xEventGroupClearBits(s_ev, GOT_IP | LOST);
        esp_wifi_connect();
        EventBits_t b = xEventGroupWaitBits(s_ev, GOT_IP, pdFALSE, pdFALSE, pdMS_TO_TICKS(15000));
        if (!(b & GOT_IP)) {
            set_status(AP_OFFLINE, "Couldn't join %s", s_ssid);
            esp_wifi_disconnect();
            for (int i = 0; i < 50 && !s_retry; i++) vTaskDelay(pdMS_TO_TICKS(100));
            s_retry = false;
        } else {
            set_status(AP_READY, "On %s", s_ssid);
            ESP_LOGI(TAG, "on %s", s_ssid);
        }
    }
}

void start()
{
    s_ev = xEventGroupCreate();
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&ic);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    xTaskCreatePinnedToCore(task, "wifi_join", 4096, nullptr, 5, nullptr, 0);
}

bool online() { return s_online; }
uint8_t phase() { return s_phase; }
const char *status() { return s_status; }
const char *ssid() { return s_online ? s_ssid : ""; }
void retry() { s_retry = true; }

}  // namespace net

// ================================================================ the request
namespace ai {

struct Job {
    aistream::Provider provider;
    std::string url, body, key;
    aistream::Sink *sink;
    char retry_after[12];
};
static volatile bool s_busy, s_cancel;

static esp_err_t on_http(esp_http_client_event_t *e)
{
    Job *j = (Job *)e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && j && !strcasecmp(e->header_key, "retry-after"))
        snprintf(j->retry_after, sizeof j->retry_after, "%s", e->header_value);
    return ESP_OK;
}

// an HTTP error, said plainly
static std::string explain(int status, const std::string &msg, const Job &j)
{
    char b[160];
    bool local = j.provider == aistream::LOCAL;
    if (j.provider == aistream::OPENAI) {   // OpenRouter and friends: their own message says it best
        switch (status) {
            case 401: return "API key not accepted: check it in Settings";
            case 402: return "This model needs credit on the account: pick a :free one";
            case 429: return msg.find("per-day") != std::string::npos ? "Free daily limit reached: try again tomorrow" : "Rate limited: try again in a minute";
            default: break;
        }
    }
    switch (status) {
        case 401: return local ? "The server wants a login" : "API key not accepted: check it in Settings";
        case 403: return local ? "The server refused" : "This API key isn't allowed to do that";
        case 404: return local ? "Model not found on the server: " + msg : "Model not found: check it in Settings";
        case 413: return "The conversation is too long: start a new chat (Ctrl N)";
        case 429:
            snprintf(b, sizeof b, "Rate limited: try again%s%s%s", j.retry_after[0] ? " in " : " soon", j.retry_after, j.retry_after[0] ? " s" : "");
            return b;
        case 529: return "Anthropic is overloaded: try again in a moment";
        default:
            if (!msg.empty()) return msg;
            snprintf(b, sizeof b, "The server answered %d", status);
            return b;
    }
}

static void task(void *arg)
{
    Job *j = (Job *)arg;
    aistream::Sink *sink = j->sink;
    bool claude = j->provider == aistream::CLAUDE;
    esp_http_client_config_t hc = {};
    hc.url = j->url.c_str();
    hc.method = HTTP_METHOD_POST;
    hc.timeout_ms = 15000;
    hc.buffer_size = 2048;
    hc.buffer_size_tx = 1536;
    hc.keep_alive_enable = false;
    hc.event_handler = on_http;
    hc.user_data = j;
    if (!strncmp(j->url.c_str(), "https", 5)) hc.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    std::string err;
    if (!c) err = "Out of memory";
    if (c) {
        esp_http_client_set_header(c, "Content-Type", "application/json");
        if (j->provider == aistream::OPENAI) {
            std::string auth = "Bearer " + j->key;
            esp_http_client_set_header(c, "Authorization", auth.c_str());
            esp_http_client_set_header(c, "X-Title", "MicroAI");   // OpenRouter shows the app's name with its requests
        }
        if (claude) {
            esp_http_client_set_header(c, "x-api-key", j->key.c_str());
            esp_http_client_set_header(c, "anthropic-version", "2026-10-21");
            if (j->body.find("\"fallbacks\"") != std::string::npos) esp_http_client_set_header(c, "anthropic-beta", "server-side-fallback-2026-07-01");
        }
        bool sse = j->provider != aistream::LOCAL;
        esp_http_client_set_header(c, "Accept", sse ? "text/event-stream" : "application/x-ndjson");
        int64_t t0 = esp_timer_get_time();
        esp_err_t e = esp_http_client_open(c, (int)j->body.size());
        if (e != ESP_OK) err = claude ? "Can't reach api.anthropic.com" : j->provider == aistream::OPENAI ? "Can't reach the server: check its address"
                                                                                              : "Can't reach the local server: check its address";
        else {
            int off = 0, n = (int)j->body.size();
            while (off < n) {
                int w = esp_http_client_write(c, j->body.data() + off, n - off);
                if (w <= 0) { err = "The connection dropped while sending"; break; }
                off += w;
            }
            std::string().swap(j->body);   // its memory back, before the answer comes
            if (err.empty()) {
                esp_http_client_fetch_headers(c);
                int status = esp_http_client_get_status_code(c);
                ESP_LOGI(TAG, "HTTP %d after %d ms", status, (int)((esp_timer_get_time() - t0) / 1000));
                esp_http_client_set_timeout_ms(c, 1500);   // short reads, so a stop is quick
                static char buf[1024];
                if (status != 200) {
                    std::string body;
                    int64_t idle = esp_timer_get_time();
                    while (body.size() < 4096 && !s_cancel) {
                        int r = esp_http_client_read(c, buf, sizeof buf);
                        if (r == -ESP_ERR_HTTP_EAGAIN) { if (esp_timer_get_time() - idle > 15000000) break; continue; }
                        if (r <= 0) break;
                        body.append(buf, r);
                    }
                    err = explain(status, aistream::error_message(body), *j);
                } else {
                    aistream::ClaudeReader cr(sink);
                    aistream::LocalReader lr(sink);
                    aistream::OpenAIReader orr(sink);
                    bool oa = j->provider == aistream::OPENAI;
                    int64_t idle = esp_timer_get_time();
                    for (;;) {
                        if (s_cancel) break;
                        int r = esp_http_client_read(c, buf, sizeof buf);
                        if (r == -ESP_ERR_HTTP_EAGAIN) {   // nothing yet (the model may be thinking)
                            if (esp_timer_get_time() - idle > 120000000) { err = "No answer for two minutes"; break; }
                            continue;
                        }
                        if (r < 0) { err = "The connection dropped"; break; }
                        if (r == 0) break;   // the end
                        idle = esp_timer_get_time();
                        if (claude) cr.feed(buf, r); else if (oa) orr.feed(buf, r); else lr.feed(buf, r);
                        if (claude ? cr.done : oa ? orr.done : lr.done) break;
                    }
                    if (claude) cr.feed("\n\n", 2); else if (oa) orr.feed("\n", 1); else lr.feed("\n", 1);   // a last event without its ending
                    bool done = claude ? cr.done : oa ? (orr.done || orr.stopped) : lr.done;
                    if (err.empty() && !s_cancel && !done) err = "The answer stopped early";
                }
            }
        }
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    if (!s_cancel && !err.empty()) sink->error(err.c_str());
    ESP_LOGI(TAG, "request done%s%s", err.empty() ? "" : ": ", err.c_str());
    delete j;
    s_busy = false;
    vTaskDelete(nullptr);
}

bool start(aistream::Provider p, const std::string &url, std::string body, const char *api_key, aistream::Sink *sink)
{
    if (s_busy) return false;
    Job *j = new Job();
    j->provider = p;
    j->url = url;
    j->body = std::move(body);
    j->key = api_key ? api_key : "";
    j->sink = sink;
    j->retry_after[0] = 0;
    s_cancel = false;
    s_busy = true;
    if (xTaskCreatePinnedToCore(task, "ai_req", 8192, j, 6, nullptr, 1) != pdPASS) {
        delete j;
        s_busy = false;
        return false;
    }
    return true;
}

bool busy() { return s_busy; }
void cancel() { s_cancel = true; }

}  // namespace ai
