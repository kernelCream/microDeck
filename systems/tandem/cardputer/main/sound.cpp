// The speaker: an ES8311 codec on I2S. One task feeds it, from Groove's engine, from samples that come over the link, or
// from a tone; with nothing to play it sleeps and the clocks stop.
#include "hw.h"
#include "engine.h"
#include "plat.h"
#include "service.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <errno.h>
#include <math.h>
#include <string.h>

namespace plat {
uint32_t millis() { return hw::millis(); }
uint32_t random() { return esp_random(); }
void *fast_alloc(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
void fast_free(void *p) { heap_caps_free(p); }
}

namespace sound {
enum Mode { NOTHING, PCM, GROOVE };
constexpr int BLOCK = 64;
constexpr uint32_t ROOM = 8192;           // samples held for a player
static TaskHandle_t s_task;
static i2s_chan_handle_t s_tx;
static bool s_on;                         // the clocks run (this task's)
static std::atomic<int> s_mode{NOTHING}, s_rate{32000}, s_gain{92};
static std::atomic<bool> s_busy{false};   // inside a block of somebody's sound
static int16_t *s_ring;
static std::atomic<uint32_t> s_w{0}, s_r{0};
static std::atomic<uint32_t> s_tone{0};   // hz << 16 | ms, taken by the task

static void clocks(bool on, int rate)
{
    static int now;
    if (on == s_on && rate == now) return;
    if (s_on) i2s_channel_disable(s_tx), s_on = false;
    if (!on) return;
    if (rate != now) {
        i2s_std_clk_config_t c = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate);
        i2s_channel_reconfig_std_clock(s_tx, &c);
        now = rate;
    }
    s_on = i2s_channel_enable(s_tx) == ESP_OK;
    // the codec takes its own clock from the bit clock, so it's set up with that running
    static bool codec;
    if (codec) return;
    static const uint8_t R[][2] = {{0x00, 0x80}, {0x01, 0xB5}, {0x02, 0x18}, {0x0D, 0x01}, {0x12, 0x00}, {0x13, 0x10}, {0x32, 0xBF}, {0x37, 0x08}};
    auto d = hw::i2c(0x18);
    codec = d != nullptr;
    for (auto &r : R) codec = codec && i2c_master_transmit(d, r, 2, 50) == ESP_OK;
    if (!codec) ESP_LOGW("sound", "the codec doesn't answer");
}

static void run(void *)
{
    int16_t b[BLOCK];
    float ph = 0, inc = 0;
    int left = 0, len = 0;
    uint32_t quiet = 0;
    for (;;) {
        const uint32_t t = s_tone.exchange(0);
        if (t) { len = left = (int)(t & 0xFFFF) * s_rate / 1000; inc = (float)(t >> 16) * 6.2831853f / (float)s_rate; ph = 0; }
        s_busy = true;
        const int mode = s_mode;
        if (mode == NOTHING && !left) {
            s_busy = false;
            if (!quiet) quiet = hw::millis() | 1;
            if (hw::millis() - quiet > 1500) { clocks(false, s_rate); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); quiet = 0; continue; }
        } else quiet = 0;
        clocks(true, s_rate);
        if (mode == GROOVE) engine::block(b, BLOCK);
        else {
            const uint32_t r = s_r, have = mode == PCM ? s_w - r : 0, n = have < BLOCK ? have : BLOCK;
            for (uint32_t i = 0; i < n; i++) b[i] = s_ring[(r + i) % ROOM];
            memset(b + n, 0, (BLOCK - n) * 2);
            s_r = r + n;
        }
        s_busy = false;
        if (left) {
            const int edge = s_rate / 200;   // 5 ms in and out: no clicks
            for (int i = 0; i < BLOCK && left; i++, left--) {
                const int in = len - left, e = in < left ? in : left;
                const float v = sinf(ph) * 9000 * (e < edge ? (float)e / (float)edge : 1);
                const int s = b[i] + (int)v;
                b[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
                if ((ph += inc) > 6.2831853f) ph -= 6.2831853f;
            }
        }
        const int g = s_gain;
        for (auto &s : b) s = (int16_t)(s * g >> 8);
        size_t done;
        if (s_on) i2s_channel_write(s_tx, b, sizeof b, &done, 200);
        else vTaskDelay(2);
    }
}
static void wake() { if (s_task) xTaskNotifyGive(s_task); }
static void stop()   // and out of whoever's memory it was in
{
    s_mode = NOTHING;
    while (s_busy) vTaskDelay(1);
}

void init()
{
    i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    c.dma_desc_num = 4, c.dma_frame_num = 128;   // 16 ms from a key to the speaker at 32 kHz
    c.auto_clear = true;
    if (i2s_new_channel(&c, &s_tx, nullptr) != ESP_OK) return;
    i2s_std_config_t s = {};
    s.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(32000);
    s.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    s.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    s.gpio_cfg.mclk = I2S_GPIO_UNUSED, s.gpio_cfg.bclk = (gpio_num_t)PIN_I2S_BCLK, s.gpio_cfg.ws = (gpio_num_t)PIN_I2S_WS;
    s.gpio_cfg.dout = (gpio_num_t)PIN_I2S_DOUT, s.gpio_cfg.din = I2S_GPIO_UNUSED;
    if (i2s_channel_init_std_mode(s_tx, &s) != ESP_OK) return;
    xTaskCreatePinnedToCore(run, "sound", 6144, nullptr, 18, &s_task, 1);
}

void volume(int pct)
{
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    s_gain = pct * pct * 256 / 10000 + (pct ? 1 : 0);   // ears hear it as even steps
}
void tone(int hz, int ms)
{
    if (hz < 20 || ms <= 0) return;
    s_tone = (uint32_t)(hz > 12000 ? 12000 : hz) << 16 | (uint32_t)(ms > 5000 ? 5000 : ms);
    wake();
}

int pcm_open(int rate)
{
    if (s_mode == GROOVE) return -EBUSY;
    if (rate < 8000 || rate > 48000) return -EINVAL;
    stop();
    if (!s_ring) s_ring = (int16_t *)plat::fast_alloc(ROOM * 2);
    if (!s_ring) return -ENOMEM;
    s_w = 0, s_r = 0;
    s_rate = rate;
    s_mode = PCM;
    wake();
    return 0;
}
void pcm(const int16_t *s, size_t n)
{
    if (s_mode != PCM) return;
    const uint32_t w = s_w, room = ROOM - (w - s_r);
    if (n > room) n = room;
    for (size_t i = 0; i < n; i++) s_ring[(w + i) % ROOM] = s[i];
    s_w = w + (uint32_t)n;
}
uint32_t pcm_played() { return s_r; }
uint32_t pcm_room() { return ROOM; }
void pcm_close()
{
    if (s_mode != PCM) return;
    stop();
    plat::fast_free(s_ring);
    s_ring = nullptr;
    s_rate = 32000;
}

static std::atomic<bool> s_groove{false}, s_ticking{false};
int groove(bool on, std::function<void(uint8_t, const void *, size_t)> out)
{
    if (on == s_groove) return 0;
    if (on) {
        if (s_mode == PCM) return -EBUSY;
        if (!::groove::open(std::move(out))) return -ENOMEM;
        s_rate = SAMPLE_RATE;
        s_groove = true;
        s_mode = GROOVE;
        wake();
        return 0;
    }
    s_groove = false;
    stop();
    while (s_ticking) vTaskDelay(1);
    ::groove::close();
    return 0;
}
void groove_tick()
{
    s_ticking = true;   // (first: whoever closes it looks at this after s_groove)
    if (s_groove) ::groove::tick();
    s_ticking = false;
}
}
