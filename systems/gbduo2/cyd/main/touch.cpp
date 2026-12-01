// XPT2046 on its own pins, bit-banged, sampled as cyd-mirror samples it, so the Cardputer's calibration
// and tap handling (GBDuo's cyd.cpp) see the same raw numbers.
#include "touch.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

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
