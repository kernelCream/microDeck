#include "hw.h"
#include "bmi270_config.h"
#include "kbd_ghost.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "hw";

namespace hw {
static i2c_master_bus_handle_t s_bus;
static struct { uint8_t addr; i2c_master_dev_handle_t h; } s_devs[4];
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static i2c_master_dev_handle_t s_kbd, s_imu;

uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }

i2c_master_dev_handle_t i2c(uint8_t addr)
{
    for (auto &d : s_devs) if (d.h && d.addr == addr) return d.h;
    for (auto &d : s_devs) {
        if (d.h) continue;
        i2c_device_config_t c = {};
        c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        c.device_address = addr;
        c.scl_speed_hz = 400000;
        if (i2c_master_bus_add_device(s_bus, &c, &d.h) != ESP_OK) { d.h = nullptr; return nullptr; }
        d.addr = addr;
        return d.h;
    }
    return nullptr;
}
std::vector<uint8_t> i2c_scan()
{
    std::vector<uint8_t> v;
    for (int a = 8; a < 0x78; a++) if (i2c_master_probe(s_bus, (uint16_t)a, 10) == ESP_OK) v.push_back((uint8_t)a);
    return v;
}

static bool wr(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v)
{
    const uint8_t b[2] = {reg, v};
    return i2c_master_transmit(d, b, 2, 20) == ESP_OK;
}
static int rd(i2c_master_dev_handle_t d, uint8_t reg)
{
    uint8_t v = 0;
    return i2c_master_transmit_receive(d, &reg, 1, &v, 1, 20) == ESP_OK ? v : -1;
}

// ---------------------------------------------------------------- the keyboard: a TCA8418, 7 rows by 8 columns
static kbd::Ghost s_ghost;   // the keys have no diodes: this drops the ones nobody pressed
static uint64_t s_held;

static void kbd_init()
{
    s_kbd = i2c(0x34);
    static const uint8_t R[][2] = {{0x23, 0}, {0x24, 0}, {0x25, 0}, {0x20, 0xFF}, {0x21, 0xFF}, {0x22, 0xFF}, {0x26, 0}, {0x27, 0}, {0x28, 0},
                                   {0x1A, 0xFF}, {0x1B, 0xFF}, {0x1C, 0xFF}, {0x1D, 0x7F}, {0x1E, 0xFF}};
    for (auto &r : R) if (!s_kbd || !wr(s_kbd, r[0], r[1])) { ESP_LOGE(TAG, "the keyboard doesn't answer"); s_kbd = nullptr; return; }
    for (int i = 0; i < 16 && rd(s_kbd, 0x04) > 0; i++) {}
    wr(s_kbd, 0x02, 3);
    const int cfg = rd(s_kbd, 0x01);
    wr(s_kbd, 0x01, (uint8_t)((cfg < 0 ? 0 : cfg) | 0x03));
}

void keys(const std::function<void(uint64_t)> &out)
{
    auto change = [&](int key, bool down) {
        s_held = down ? s_held | 1ull << key : s_held & ~(1ull << key);
        out(s_held);
    };
    if (s_kbd) {
        const int cnt = rd(s_kbd, 0x03);
        for (int i = 0, n = cnt > 0 ? cnt & 15 : 0; i < n; i++) {
            const int ev = rd(s_kbd, 0x04);
            if (ev <= 0) break;
            const int k = (ev & 0x7F) - 1, tr = k / 10, tc = k % 10;
            if (tr > 6 || tc > 7) continue;
            s_ghost.change(tc % 4 * 14 + tr * 2 + (tc > 3), ev & 0x80, millis(), change);
        }
        const int st = cnt > 0 ? rd(s_kbd, 0x02) : 0;
        if (st > 0 && (st & 0x08)) {   // more happened than it holds: some may never be let go of, so all are
            s_ghost.clear();
            s_held &= 1ull << 60;
            out(s_held);
        }
        if (cnt > 0) wr(s_kbd, 0x02, 0x1F);
    }
    s_ghost.tick(millis(), change);
    static bool was;
    static uint8_t same;
    const bool g = g0();
    if (g == was) same = 0;
    else if (++same >= 3) { was = g, same = 0; change(60, g); }   // it bounces
}
bool g0() { return gpio_get_level((gpio_num_t)PIN_G0) == 0; }

// ---------------------------------------------------------------- the battery, half of its voltage on GPIO10
float battery_volts()
{
    static float v;
    if (!s_adc) return 0;
    int sum = 0, n = 0;
    for (int i = 0; i < 8; i++) {
        int raw = 0, mv = 0;
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_9, &raw) != ESP_OK) continue;
        sum += s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK ? mv : raw * 3100 / 4095, n++;
    }
    if (!n) return v;
    const float now = (float)sum / (float)n * 2 / 1000;
    return v = v == 0 ? now : v * 0.8f + now * 0.2f;
}
int battery_pct()
{
    // a lithium cell under a light load
    static const float C[][2] = {{3.30f, 0}, {3.50f, 6}, {3.62f, 15}, {3.70f, 28}, {3.76f, 42}, {3.84f, 57}, {3.93f, 72}, {4.02f, 85}, {4.12f, 97}, {4.16f, 100}};
    const float v = battery_volts();
    if (v < 2.8f || v > 4.7f) return -1;
    if (v <= C[0][0]) return 0;
    for (int i = 1; i < 10; i++) if (v < C[i][0]) return (int)(C[i - 1][1] + (v - C[i - 1][0]) / (C[i][0] - C[i - 1][0]) * (C[i][1] - C[i - 1][1]) + 0.5f);
    return 100;
}
bool usb() { return usb_serial_jtag_is_connected(); }

// ---------------------------------------------------------------- motion: a BMI270
bool imu_init()
{
    for (uint8_t a : {0x68, 0x69}) {
        if (i2c_master_probe(s_bus, a, 10) != ESP_OK) continue;
        s_imu = i2c(a);
        if (s_imu && rd(s_imu, 0x00) == 0x24) break;
        s_imu = nullptr;
    }
    if (!s_imu) { ESP_LOGW(TAG, "no motion sensor"); return false; }
    wr(s_imu, 0x7E, 0xB6);   // reset, then its own program is loaded into it
    vTaskDelay(pdMS_TO_TICKS(5));
    wr(s_imu, 0x7C, 0x00);
    vTaskDelay(pdMS_TO_TICKS(2));
    wr(s_imu, 0x59, 0x00);
    uint8_t c[33] = {0x5E};
    for (size_t o = 0; o < sizeof BMI270_CONFIG; o += 32) {
        const size_t n = sizeof BMI270_CONFIG - o < 32 ? sizeof BMI270_CONFIG - o : 32;
        wr(s_imu, 0x5B, (uint8_t)(o / 2 & 15)), wr(s_imu, 0x5C, (uint8_t)(o / 2 >> 4));
        memcpy(c + 1, BMI270_CONFIG + o, n);
        if (i2c_master_transmit(s_imu, c, n + 1, 100) != ESP_OK) { s_imu = nullptr; return false; }
    }
    wr(s_imu, 0x59, 0x01);
    vTaskDelay(pdMS_TO_TICKS(25));
    if ((rd(s_imu, 0x21) & 15) != 1) { ESP_LOGW(TAG, "the motion sensor didn't start"); s_imu = nullptr; return false; }
    wr(s_imu, 0x7D, 0x06);   // accelerometer and gyro, 100 Hz +-2 g and 200 Hz +-500 degrees a second
    wr(s_imu, 0x40, 0xA8), wr(s_imu, 0x41, 0x00), wr(s_imu, 0x42, 0xE9), wr(s_imu, 0x43, 0x02), wr(s_imu, 0x7C, 0x02);
    return true;
}
bool imu_read(int16_t mg[3], int16_t dd[3])
{
    uint8_t reg = 0x0C, b[12];
    if (!s_imu || i2c_master_transmit_receive(s_imu, &reg, 1, b, 12, 20) != ESP_OK) return false;
    for (int i = 0; i < 3; i++) {
        mg[i] = (int16_t)((int16_t)(b[2 * i] | b[2 * i + 1] << 8) * 1000 / 16384);
        dd[i] = (int16_t)((int16_t)(b[6 + 2 * i] | b[7 + 2 * i] << 8) * 100 / 655);
    }
    return true;
}

void sleep_parts()
{
    if (s_imu) wr(s_imu, 0x7D, 0x00);
    if (auto c = i2c(0x18)) wr(c, 0x00, 0x1F);   // the codec, held in reset
}

void init()
{
    i2c_master_bus_config_t b = {};
    b.i2c_port = I2C_NUM_0;
    b.sda_io_num = (gpio_num_t)PIN_SDA, b.scl_io_num = (gpio_num_t)PIN_SCL;
    b.clk_source = I2C_CLK_SRC_DEFAULT;
    b.glitch_ignore_cnt = 7;
    b.flags.enable_internal_pullup = true;
    ESP_ERROR_CHECK(i2c_new_master_bus(&b, &s_bus));
    gpio_config_t g = {};
    g.pin_bit_mask = 1ull << PIN_G0, g.mode = GPIO_MODE_INPUT, g.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&g);
    adc_oneshot_unit_init_cfg_t u = {};
    u.unit_id = ADC_UNIT_1;
    if (adc_oneshot_new_unit(&u, &s_adc) == ESP_OK) {
        adc_oneshot_chan_cfg_t c = {};
        c.atten = ADC_ATTEN_DB_12, c.bitwidth = ADC_BITWIDTH_DEFAULT;
        adc_oneshot_config_channel(s_adc, ADC_CHANNEL_9, &c);
        adc_cali_curve_fitting_config_t f = {};
        f.unit_id = ADC_UNIT_1, f.chan = ADC_CHANNEL_9, f.atten = ADC_ATTEN_DB_12, f.bitwidth = ADC_BITWIDTH_DEFAULT;
        if (adc_cali_create_scheme_curve_fitting(&f, &s_cali) != ESP_OK) s_cali = nullptr;
    }
    kbd_init();
}
}
