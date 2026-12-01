#include "hw.h"
#include "board.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "hw";

namespace hw {

static i2c_master_bus_handle_t s_bus;
static struct { uint8_t addr; i2c_master_dev_handle_t h; } s_devs[4];
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static float s_vbat = 0;

void init()
{
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = (gpio_num_t)PIN_I2C_SDA;
    bc.scl_io_num = (gpio_num_t)PIN_I2C_SCL;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &s_bus));

    gpio_config_t g = {};
    g.pin_bit_mask = 1ULL << PIN_BTN_G0;
    g.mode = GPIO_MODE_INPUT;
    g.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&g);

    adc_oneshot_unit_init_cfg_t uc = {};
    uc.unit_id = ADC_UNIT_1;
    if (adc_oneshot_new_unit(&uc, &s_adc) == ESP_OK) {
        adc_oneshot_chan_cfg_t cc = {};
        cc.atten = ADC_ATTEN_DB_12;
        cc.bitwidth = ADC_BITWIDTH_DEFAULT;
        adc_oneshot_config_channel(s_adc, ADC_CHANNEL_9, &cc);   // GPIO10
        adc_cali_curve_fitting_config_t cf = {};
        cf.unit_id = ADC_UNIT_1;
        cf.chan = ADC_CHANNEL_9;
        cf.atten = ADC_ATTEN_DB_12;
        cf.bitwidth = ADC_BITWIDTH_DEFAULT;
        if (adc_cali_create_scheme_curve_fitting(&cf, &s_cali) != ESP_OK) s_cali = nullptr;
    } else {
        s_adc = nullptr;
    }
}

i2c_master_dev_handle_t i2c_dev(uint8_t addr)
{
    for (auto &d : s_devs)
        if (d.h && d.addr == addr) return d.h;
    for (auto &d : s_devs) {
        if (d.h) continue;
        i2c_device_config_t dc = {};
        dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        dc.device_address = addr;
        dc.scl_speed_hz = 400000;
        if (i2c_master_bus_add_device(s_bus, &dc, &d.h) != ESP_OK) {
            ESP_LOGE(TAG, "i2c device %02x", addr);
            return nullptr;
        }
        d.addr = addr;
        return d.h;
    }
    return nullptr;
}

i2c_master_bus_handle_t i2c_bus() { return s_bus; }

bool g0_down() { return gpio_get_level((gpio_num_t)PIN_BTN_G0) == 0; }

uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }

float battery_volts()
{
    if (!s_adc) return 0;
    int sum = 0, n = 0;
    for (int i = 0; i < 4; i++) {
        int raw = 0, mv = 0;
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_9, &raw) != ESP_OK) continue;
        if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) sum += mv;
        else sum += raw * 3100 / 4095;
        n++;
    }
    if (!n) return 0;
    float v = sum / (float)n * 2 / 1000.0f;
    s_vbat = s_vbat == 0 ? v : s_vbat * 0.8f + v * 0.2f;
    return s_vbat;
}

int battery_pct()
{
    float v = battery_volts();
    if (v < 2.8f || v > 4.6f) return -1;
    int p = (int)((v - 3.35f) / (4.15f - 3.35f) * 100);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}

}  // namespace hw
