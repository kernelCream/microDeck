#include "touch.h"
#include "board.h"
#include "driver/i2c_master.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

namespace touch {
namespace {

i2c_master_bus_handle_t s_bus;
i2c_master_dev_handle_t s_dev;
bool s_ok, s_have_cal, s_flip;
Cal s_cal = {1, 1.0f, 0.0f, -1.0f, 239.0f};   // a guess until the setup is done
volatile bool s_down;
volatile int s_px, s_py;
volatile uint32_t s_last;
volatile bool s_inj, s_inj_down;
volatile int s_ix, s_iy;

uint32_t now_ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

void poll_task(void *)
{
    int misses = 0;
    for (;;) {
        uint8_t reg = 0x01, b[6];
        if (i2c_master_transmit_receive(s_dev, &reg, 1, b, 6, 20) == ESP_OK) {
            int fingers = b[1] & 0x0F;
            if (fingers > 0) {
                s_px = (b[2] & 0x0F) << 8 | b[3];
                s_py = (b[4] & 0x0F) << 8 | b[5];
                s_down = true;
                s_last = now_ms();
                misses = 0;
            } else if (++misses >= 3) {   // a lifted finger must stay lifted for a few polls
                s_down = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

}  // namespace

bool init()
{
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = 0;
    bc.sda_io_num = (gpio_num_t)PIN_TP_SDA;
    bc.scl_io_num = (gpio_num_t)PIN_TP_SCL;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    if (i2c_new_master_bus(&bc, &s_bus) != ESP_OK) return false;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = TP_ADDR;
    dc.scl_speed_hz = 400000;
    if (i2c_master_bus_add_device(s_bus, &dc, &s_dev) != ESP_OK) return false;
    s_ok = i2c_master_probe(s_bus, TP_ADDR, 50) == ESP_OK;
    if (s_ok) {
        uint8_t no_sleep[2] = {0xFE, 0x01};   // keep it awake (it answers nothing while asleep)
        i2c_master_transmit(s_dev, no_sleep, 2, 50);
    }
    ESP_LOGI("touch", "CST816D %s", s_ok ? "found" : "NOT found");
    nvs_handle_t h;
    if (nvs_open("rc5", NVS_READONLY, &h) == ESP_OK) {
        Cal c;
        size_t n = sizeof c;
        if (nvs_get_blob(h, "tcal", &c, &n) == ESP_OK && n == sizeof c) { s_cal = c; s_have_cal = true; }
        nvs_close(h);
    }
    xTaskCreate(poll_task, "touch", 3072, nullptr, 14, nullptr);
    return s_ok;
}

bool ok() { return s_ok; }
bool have_cal() { return s_have_cal; }
const Cal &cal() { return s_cal; }
uint32_t last_ms() { return s_last; }
void set_flip(bool f) { s_flip = f; }

void set_cal(const Cal &c)
{
    s_cal = c;
    s_have_cal = true;
    nvs_handle_t h;
    if (nvs_open("rc5", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "tcal", &c, sizeof c);
    nvs_commit(h);
    nvs_close(h);
}

void inject(bool down, int x, int y)
{
    s_ix = x, s_iy = y;
    s_inj_down = down;
    s_inj = down;
    if (down) s_last = now_ms();
}

bool raw(int *px, int *py)
{
    if (!s_down) return false;
    *px = s_px, *py = s_py;
    return true;
}

bool read(int *x, int *y)
{
    if (s_inj) { *x = s_ix, *y = s_iy; return true; }
    int px, py;
    if (!raw(&px, &py)) return false;
    float u = s_cal.swap ? py : px, v = s_cal.swap ? px : py;
    int sx = (int)(s_cal.ax * u + s_cal.bx), sy = (int)(s_cal.ay * v + s_cal.by);
    if (s_flip) sx = SW - 1 - sx, sy = SH - 1 - sy;
    *x = sx < 0 ? 0 : sx >= SW ? SW - 1 : sx;
    *y = sy < 0 ? 0 : sy >= SH ? SH - 1 : sy;
    return true;
}

}  // namespace touch
