#include "hw.h"
#include "board.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <string.h>
#include "nvs.h"
#include "driver/usb_serial_jtag.h"

static const char *TAG = "hw";

namespace hw {

static i2c_master_bus_handle_t s_bus;
static struct { uint8_t addr; i2c_master_dev_handle_t h; } s_devs[4];
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static float s_vbat = 0;      // the cell, smoothed, as measured (before calibration)
static float s_gain = 1.0f;   // calibration: the ADC and the divider are a few % off on each board
static int s_last_pct = -1;
static bool s_chg;            // on the charger (see track())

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

bool g0_down() { return gpio_get_level((gpio_num_t)PIN_BTN_G0) == 0; }

uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }

float battery_raw_volts()
{
    if (!s_adc) return 0;
    int sum = 0, n = 0;
    for (int i = 0; i < 8; i++) {
        int raw = 0, mv = 0;
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_9, &raw) != ESP_OK) continue;
        if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) sum += mv;
        else sum += raw * 3100 / 4095;
        n++;
    }
    if (!n) return 0;
    float v = sum / (float)n * 2 / 1000.0f;   // a 1:2 divider on G10
    s_vbat = s_vbat == 0 ? v : s_vbat * 0.8f + v * 0.2f;
    static uint32_t s_log;
    if (millis() - s_log > 30000) {
        s_log = millis();
        ESP_LOGI(TAG, "battery %.3f V (pin %d mV), %d %%, %s", s_vbat * s_gain, sum / n, s_last_pct,
                 s_chg ? "charging" : "on battery");
    }
    return s_vbat;
}

float battery_volts() { return battery_raw_volts() * s_gain; }

// ---- calibration: a ratio kept in NVS ("tdhome"/"batgain", parts per 10000)
void battery_load_cal()
{
    nvs_handle_t h;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return;
    uint16_t g = 0;
    if (nvs_get_u16(h, "batgain", &g) == ESP_OK && g >= 8500 && g <= 11500) s_gain = g / 10000.0f;
    nvs_close(h);
}

static void save_gain()
{
    nvs_handle_t h;
    if (nvs_open("tdhome", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u16(h, "batgain", (uint16_t)(s_gain * 10000 + 0.5f));
    nvs_commit(h);
    nvs_close(h);
}

float battery_gain() { return s_gain; }

int battery_calibrate_full()
{
    const float v = battery_raw_volts();
    // On USB the charger holds the cell up: that is not what "full" reads on the battery.
    if (v > 4.25f || usb_serial_jtag_is_connected()) return 1;
    if (v < 3.70f) return 2;   // nowhere near full (or not measurable)
    const float g = BATT_FULL_V / v;
    if (g < 0.85f || g > 1.15f) return 2;
    s_gain = g;
    s_last_pct = -1;
    save_gain();
    return 0;
}

void battery_reset_cal()
{
    s_gain = 1.0f;
    s_last_pct = -1;
    save_gain();
}

// ---- charging: the ADV has no charger status pin, so it is read off the cell itself.
// Plugged into a computer the USB port says so. On a wall charger the cell climbs steadily
// (a few mV every 30 s), which a cell running the deck never does for long; unplugging drops it
// by ~0.1 V at once. And above a full cell's voltage it can only be on the charger.
static float s_ring[4];
static int s_ring_n;
static uint32_t s_ring_t, s_track_t;
static bool s_rising;
static float s_peak, s_v;

static void track()
{
    const uint32_t now = millis();
    if (s_track_t && now - s_track_t < 1000) return;
    s_track_t = now;
    s_v = battery_volts();
    if (!s_ring_t || now - s_ring_t >= 30000) {
        s_ring_t = now;
        if (s_ring_n == 4) memmove(s_ring, s_ring + 1, sizeof s_ring - sizeof s_ring[0]);
        else s_ring_n++;
        s_ring[s_ring_n - 1] = s_v;
        if (s_ring_n == 4 && !s_rising) {
            bool up = s_ring[3] - s_ring[0] > 0.012f;
            for (int i = 1; i < 4; i++) up = up && s_ring[i] - s_ring[i - 1] > 0.002f;
            if (up) s_rising = true, s_peak = s_v;
        }
    }
    if (s_rising) {
        if (s_v > s_peak) s_peak = s_v;
        if (s_v < s_peak - 0.025f) s_rising = false, s_ring_n = 0;   // unplugged, or the charge ended
    }
    s_chg = s_rising || usb_serial_jtag_is_connected() || s_v > 4.22f;
}

bool battery_charging() { track(); return s_chg; }

// A 1-cell LiPo's voltage against its charge, with the Cardputer drawing its usual ~0.1-0.2 C (a
// resting cell reads a little higher). Straight lines between these points.
static const struct { float v; int pct; } CURVE[] = {
    {BATT_FULL_V, 100}, {4.10f, 94}, {4.05f, 88}, {4.00f, 81}, {3.95f, 73}, {3.90f, 65}, {3.86f, 57},
    {3.83f, 50}, {3.80f, 42}, {3.78f, 35}, {3.76f, 28}, {3.74f, 22}, {3.71f, 16}, {3.68f, 11},
    {3.64f, 7},  {3.58f, 4},  {3.48f, 2},  {3.35f, 0},
};

static int curve(float v)
{
    if (v >= CURVE[0].v) return 100;
    for (size_t i = 1; i < sizeof CURVE / sizeof CURVE[0]; i++) {
        if (v >= CURVE[i].v) {
            const float t = (v - CURVE[i].v) / (CURVE[i - 1].v - CURVE[i].v);
            return (int)(CURVE[i].pct + t * (CURVE[i - 1].pct - CURVE[i].pct) + 0.5f);
        }
    }
    return 0;
}

int battery_pct()
{
    track();
    const float v = s_v;
    if (v < 2.8f || v > 4.6f) return -1;
    // The charge current lifts the cell ~80 mV above what it holds; that fades out as the charger
    // tops it off at 4.2 V.
    float k = (4.20f - v) / 0.10f;
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    const int p = curve(s_chg ? v - 0.08f * k : v);
    if (s_last_pct < 0) return s_last_pct = p;
    // It moves the way the charge is going after 5 s; the other way (a load coming and going) only
    // by 3 % or more, held for 30 s.
    static uint32_t s_since;
    const int d = p - s_last_pct;
    const bool against = s_chg ? d < 0 : d > 0;
    if (d == 0 || (against && (d < 0 ? -d : d) < 3)) { s_since = 0; return s_last_pct; }
    if (!s_since) s_since = millis();
    if (millis() - s_since >= (against ? 30000u : 5000u)) s_last_pct = p, s_since = 0;
    return s_last_pct;
}

}  // namespace hw
