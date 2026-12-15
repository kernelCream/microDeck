// XPT2046 on its own pins, bit-banged, sampled as cyd-mirror samples it, so the Cardputer's calibration
// and tap handling (GBDuo's cyd.cpp) see the same raw numbers.
//
// The CYD-S3: an FT6336G (capacitive, I2C 0x38 on SDA 16 / SCL 15, reset 18). It reports where the finger
// is on the screen; the Cardputer only needs down / up from it (a tap opens the menu), so the screen's
// pixels go where the XPT2046's raw numbers did.
#include "touch.h"
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#if CONFIG_IDF_TARGET_ESP32S3
#include "driver/i2c_master.h"
#include "ili9341.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace touch {
namespace {
i2c_master_dev_handle_t s_dev;
uint32_t s_last, s_down_ms;
bool s_pressed;
int s_x, s_y, s_ups;
uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }
}  // namespace

void init()
{
    gpio_config_t g = {};
    g.pin_bit_mask = 1ULL << 18;
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    gpio_set_level(GPIO_NUM_18, 0);   // a reset, then it runs
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(GPIO_NUM_18, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = GPIO_NUM_16;
    bc.scl_io_num = GPIO_NUM_15;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = 0x38;
    dc.scl_speed_hz = 400000;
    i2c_master_bus_add_device(bus, &dc, &s_dev);
}

bool poll(uint8_t out[7])
{
    if (!s_dev || ms() - s_last < 20) return false;
    s_last = ms();
    uint8_t reg = 0x02, b[5];   // touches, then the first one's x (hi, lo) and y (hi, lo)
    if (i2c_master_transmit_receive(s_dev, &reg, 1, b, 5, 10) == ESP_OK && (b[0] & 0x0F) >= 1 && (b[0] & 0x0F) <= 2) {
        int tx = (b[1] & 0x0F) << 8 | b[2], ty = (b[3] & 0x0F) << 8 | b[4];   // the panel's portrait axes, turned 180
        // landscape, as the panel shows it now (lcd: the game's or the library's orientation, Home's flip in it)
        if (!lcd::turned_now()) s_x = ty, s_y = 239 - tx;
        else s_x = 319 - ty, s_y = tx;
        s_down_ms = ms();
        s_pressed = true;
    }
    if (s_pressed && ms() - s_down_ms > 60) {
        s_pressed = false;
        s_ups = 3;   // a lift goes three times: losing it would hold the finger down
    }
    if (!s_pressed && !s_ups) return false;
    if (!s_pressed) s_ups--;
    out[0] = (uint8_t)s_pressed;
    out[1] = (uint8_t)s_x; out[2] = (uint8_t)(s_x >> 8);
    out[3] = (uint8_t)s_y; out[4] = (uint8_t)(s_y >> 8);
    out[5] = 0xE8; out[6] = 0x03;   // (a pressure, as the XPT2046's: 1000)
    return true;
}

}  // namespace touch
#else

namespace touch {
namespace {

constexpr gpio_num_t T_CLK = GPIO_NUM_25, T_MOSI = GPIO_NUM_32, T_MISO = GPIO_NUM_39, T_CS = GPIO_NUM_33;
constexpr int XPT_X = 0xD0, XPT_Y = 0x90, XPT_Z1 = 0xB0, XPT_Z2 = 0xC0, XPT_IDLE = 0x80, Z_TOUCH = 300;
constexpr uint32_t RELEASE_MS = 60;   // a press reads as a burst of on/off samples: it ends after this long without one

uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

int xpt(uint8_t cmd)
{
    gpio_set_level(T_CS, 0);
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(T_MOSI, (cmd >> i) & 1);
        gpio_set_level(T_CLK, 1);
        esp_rom_delay_us(1);
        gpio_set_level(T_CLK, 0);
        esp_rom_delay_us(1);
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        gpio_set_level(T_CLK, 1);
        esp_rom_delay_us(1);
        v = v << 1 | gpio_get_level(T_MISO);
        gpio_set_level(T_CLK, 0);
        esp_rom_delay_us(1);
    }
    gpio_set_level(T_CS, 1);
    if (v & 0x8000) return -1;   // the null bit is always 0
    return (v >> 3) & 0xFFF;
}

int pressure()
{
    int z1 = xpt(XPT_Z1), z2 = xpt(XPT_Z2);
    if (z1 <= 0 || z2 < 0) return 0;
    int z = z1 + 4095 - z2;
    return z < 0 ? 0 : z;
}

int med3(int a, int b, int c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)); }

uint32_t s_last, s_down_ms;
bool s_pressed;
int s_x, s_y, s_z, s_ups;

}  // namespace

void init()
{
    gpio_config_t g = {};
    g.pin_bit_mask = (1ULL << T_CLK) | (1ULL << T_MOSI) | (1ULL << T_CS);
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    gpio_config_t in = {};
    in.pin_bit_mask = 1ULL << T_MISO;
    in.mode = GPIO_MODE_INPUT;
    gpio_config(&in);
    gpio_set_level(T_CS, 1);
    gpio_set_level(T_CLK, 0);
    xpt(XPT_IDLE);
}

bool poll(uint8_t out[7])
{
    if (ms() - s_last < 20) return false;
    s_last = ms();
    int z = pressure();
    if (z > Z_TOUCH) {
        int v[3], w[3];
        xpt(XPT_X);
        for (int i = 0; i < 3; i++) v[i] = xpt(XPT_X);
        xpt(XPT_Y);
        for (int i = 0; i < 3; i++) w[i] = xpt(XPT_Y);
        int x = med3(v[0], v[1], v[2]), y = med3(w[0], w[1], w[2]);
        if (x > 0 && y > 0 && x < 4095 && y < 4095) {
            s_x = x; s_y = y; s_z = z;
            s_down_ms = ms();
            s_pressed = true;
        }
    }
    xpt(XPT_IDLE);
    if (s_pressed && ms() - s_down_ms > RELEASE_MS) {
        s_pressed = false;
        s_ups = 3;   // a lift goes three times: losing it would hold the finger down
    }
    if (!s_pressed && !s_ups) return false;
    if (!s_pressed) s_ups--;
    out[0] = (uint8_t)s_pressed;
    out[1] = (uint8_t)s_x; out[2] = (uint8_t)(s_x >> 8);
    out[3] = (uint8_t)s_y; out[4] = (uint8_t)(s_y >> 8);
    out[5] = (uint8_t)s_z; out[6] = (uint8_t)(s_z >> 8);
    return true;
}

}  // namespace touch
#endif
