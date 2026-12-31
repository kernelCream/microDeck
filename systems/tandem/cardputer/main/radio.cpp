// mon0: this chip's radio, listening to a channel. It joins nothing and sends nothing: the driver runs with no interface
// at all, only its receiver.
#include "hw.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/task.h"
#include <atomic>
#include <errno.h>
#include <mutex>
#include <string.h>

namespace radio {
static std::function<void(const Frame &, const uint8_t *)> s_out;
static RingbufHandle_t s_q;
static std::atomic<bool> s_on{false}, s_busy{false};
static std::atomic<uint32_t> s_seen{0}, s_dropped{0};
static std::atomic<int> s_snap{256};
static int s_want, s_ch = 1;
static uint32_t s_hop_at;
static std::mutex s_mx;   // on, off and hopping come from two tasks

static void got(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const auto *p = (const wifi_promiscuous_pkt_t *)buf;
    if (!s_on || type == WIFI_PKT_MISC) return;
    s_seen++;
    // the driver's rate numbers -> 500 kbit/s, as radiotap has it
    static const uint8_t R[16] = {2, 4, 11, 22, 0, 4, 11, 22, 96, 48, 24, 12, 108, 72, 36, 18};
    Frame f;
    f.us = p->rx_ctrl.timestamp, f.rssi = (int8_t)p->rx_ctrl.rssi, f.channel = (uint8_t)p->rx_ctrl.channel;
    f.rate = p->rx_ctrl.sig_mode == 0 ? R[p->rx_ctrl.rate & 15] : 0;
    f.len = (uint16_t)(p->rx_ctrl.sig_len > 4 ? p->rx_ctrl.sig_len - 4 : 0);   // without its checksum
    f.cap = (uint16_t)(f.len < s_snap ? f.len : (int)s_snap);
    if (f.cap < 10) return;
    void *at;
    if (xRingbufferSendAcquire(s_q, &at, sizeof f + f.cap, 0) != pdTRUE) { s_dropped++; return; }
    memcpy(at, &f, sizeof f), memcpy((uint8_t *)at + sizeof f, p->payload, f.cap);
    xRingbufferSendComplete(s_q, at);
}
static void send(void *)
{
    for (;;) {
        size_t n;
        if (!s_q) { vTaskDelay(50); continue; }
        s_busy = true;
        uint8_t *p = s_on ? (uint8_t *)xRingbufferReceive(s_q, &n, pdMS_TO_TICKS(50)) : nullptr;
        if (p) {
            Frame f;
            memcpy(&f, p, sizeof f);
            s_out(f, p + sizeof f);
            vRingbufferReturnItem(s_q, p);
        }
        s_busy = false;
        if (!s_on) vTaskDelay(20);
    }
}

void init(std::function<void(const Frame &, const uint8_t *)> out)
{
    s_out = std::move(out);
    xTaskCreatePinnedToCore(send, "mon0", 3072, nullptr, 6, nullptr, 0);
}

static int set(bool on, int ch, int snap)
{
    s_snap = snap < 32 ? 32 : snap > 2400 ? 2400 : snap;
    if (on && s_on) {
        s_want = ch;
        if (ch) esp_wifi_set_channel((uint8_t)(s_ch = ch), WIFI_SECOND_CHAN_NONE);
        return 0;
    }
    if (on == s_on) return 0;
    if (!on) {
        s_on = false;
        esp_wifi_set_promiscuous(false);
        esp_wifi_stop();
        esp_wifi_deinit();
        while (s_busy) vTaskDelay(1);
        vRingbufferDelete(s_q);
        s_q = nullptr;
        return 0;
    }
    static bool loop;
    if (!loop) loop = esp_event_loop_create_default() == ESP_OK;
    wifi_init_config_t c = WIFI_INIT_CONFIG_DEFAULT();
    c.nvs_enable = 0;
    if (esp_wifi_init(&c) != ESP_OK) { ESP_LOGW("mon0", "no memory for the radio"); return -ENOMEM; }
    s_q = xRingbufferCreate(16 * 1024, RINGBUF_TYPE_NOSPLIT);
    if (!s_q) { esp_wifi_deinit(); return -ENOMEM; }
    wifi_country_t w = {};
    memcpy(w.cc, "01", 3);
    w.schan = 1, w.nchan = 13, w.policy = WIFI_COUNTRY_POLICY_MANUAL;
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_country(&w);
    esp_wifi_set_mode(WIFI_MODE_NULL);
    esp_wifi_start();
    wifi_promiscuous_filter_t f = {.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA};
    esp_wifi_set_promiscuous_filter(&f);
    esp_wifi_set_promiscuous_rx_cb(got);
    s_seen = 0, s_dropped = 0;
    s_want = ch, s_ch = ch ? ch : 1;
    s_on = true;
    if (esp_wifi_set_promiscuous(true) != ESP_OK) { set(false, 0, 0); return -EIO; }
    esp_wifi_set_channel((uint8_t)s_ch, WIFI_SECOND_CHAN_NONE);
    s_hop_at = hw::millis();
    return 0;
}
int monitor(bool on, int ch, int snap) { std::lock_guard<std::mutex> lk(s_mx); return set(on, ch, snap); }
void tick()
{
    if (!s_on || s_want || hw::millis() - s_hop_at < 300) return;
    std::unique_lock<std::mutex> lk(s_mx, std::try_to_lock);
    if (!lk || !s_on || s_want) return;
    s_hop_at = hw::millis();
    s_ch = s_ch % 13 + 1;
    esp_wifi_set_channel((uint8_t)s_ch, WIFI_SECOND_CHAN_NONE);
}
void stat(uint32_t *seen, uint32_t *dropped, int *ch) { *seen = s_seen, *dropped = s_dropped, *ch = s_ch; }
bool on() { return s_on; }
}
