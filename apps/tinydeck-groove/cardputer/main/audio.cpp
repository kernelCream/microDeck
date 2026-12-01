#include "audio.h"
#include "board.h"
#include "hw.h"
#include "driver/i2s_std.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "audio";

namespace audio {

static i2s_chan_handle_t s_tx;
static int s_vol = 6;
static int s_gain = 0;   // 0..256

void set_volume(int v)
{
    s_vol = v < 0 ? 0 : v > 10 ? 10 : v;
    static const uint16_t curve[11] = {0, 6, 12, 22, 36, 54, 76, 104, 140, 190, 256};
    s_gain = curve[s_vol];
}

int volume() { return s_vol; }

bool init(int rate)
{
    set_volume(s_vol);
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 4;
    cc.dma_frame_num = 128;   // 4 x 128 frames: 16 ms from a key press to the speaker
    cc.auto_clear = true;     // an empty ring plays silence, not the last buffer again
    if (i2s_new_channel(&cc, &s_tx, nullptr) != ESP_OK) return false;
    i2s_std_config_t sc = {};
    sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)rate);
    sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    sc.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;   // the mono sample on both slots
    sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    sc.gpio_cfg.bclk = (gpio_num_t)PIN_I2S_BCLK;
    sc.gpio_cfg.ws = (gpio_num_t)PIN_I2S_WS;
    sc.gpio_cfg.dout = (gpio_num_t)PIN_I2S_DOUT;
    sc.gpio_cfg.din = I2S_GPIO_UNUSED;
    if (i2s_channel_init_std_mode(s_tx, &sc) != ESP_OK || i2s_channel_enable(s_tx) != ESP_OK) {
        ESP_LOGE(TAG, "i2s");
        return false;
    }
    // The codec takes its master clock from BCLK, so BCLK runs before it is configured.
    // Registers as SnakeByte's working driver: reset, clock from SCLK x8, DAC on, 0 dB.
    i2c_master_dev_handle_t d = hw::i2c_dev(I2C_ADDR_CODEC);
    static const uint8_t regs[][2] = {
        {0x00, 0x80}, {0x01, 0xB5}, {0x02, 0x18}, {0x0D, 0x01},
        {0x12, 0x00}, {0x13, 0x10}, {0x32, 0xBF}, {0x37, 0x08},
    };
    bool ok = d != nullptr;
    for (auto &r : regs) ok = ok && i2c_master_transmit(d, r, 2, 50) == ESP_OK;
    if (!ok) ESP_LOGW(TAG, "ES8311 not answering");
    return ok;
}

int64_t write(int16_t *mono, size_t n, bool wait)
{
    if (!s_tx) return 0;
    const int g = s_gain;
    for (size_t i = 0; i < n; i++) mono[i] = (int16_t)((mono[i] * g) >> 8);
    size_t done = 0;
    int64_t t0 = esp_timer_get_time();
    i2s_channel_write(s_tx, mono, n * 2, &done, wait ? portMAX_DELAY : 0);
    return esp_timer_get_time() - t0;
}

}  // namespace audio
