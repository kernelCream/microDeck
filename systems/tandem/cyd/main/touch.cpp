// The FT6336G: up to two fingers. Nearly everything goes by the first; maps zoom with both.
#include "board.h"
#include "wm.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

namespace touch {
static i2c_master_dev_handle_t s_dev;
static bool s_turned;

static void run(void *)
{
    bool down = false;
    int x = 0, y = 0, u = -1, v = -1, miss = 0;
    TickType_t next = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&next, pdMS_TO_TICKS(down ? 8 : 12));
        uint8_t reg = 0x02, b[11];   // how many, then x and y of each (six bytes apart)
        if (i2c_master_transmit_receive(s_dev, &reg, 1, b, sizeof b, 10) != ESP_OK) continue;
        const int n = b[0] & 15;
        if (n < 1 || n > 2) {
            if (down && ++miss >= 2) down = false, u = v = -1, wm::input_touch(false, x, y);   // it misses a reading now and then
            continue;
        }
        miss = 0;
        auto place = [](const uint8_t *p, int *sx, int *sy) {
            const int rx = (p[0] & 15) << 8 | p[1], ry = (p[2] & 15) << 8 | p[3], a = s_turned ? 319 - ry : ry, c = s_turned ? rx : 239 - rx;
            *sx = a < 0 ? 0 : a > 319 ? 319 : a, *sy = c < 0 ? 0 : c > 239 ? 239 : c;
        };
        int sx, sy, su = -1, sv = -1;
        place(b + 1, &sx, &sy);
        if (n == 2) place(b + 7, &su, &sv);
        if (down && abs(sx - x) < 2 && abs(sy - y) < 2 && (su >= 0) == (u >= 0) && abs(su - u) < 2 && abs(sv - v) < 2) continue;   // a still finger isn't quite still
        down = true, x = sx, y = sy, u = su, v = sv;
        wm::input_touch(true, x, y, u, v);
    }
}

void start()
{
    s_turned = dev::nvs_u8("flip", 0);
    gpio_config_t g = {};
    g.pin_bit_mask = 1ull << 18, g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    gpio_set_level(GPIO_NUM_18, 0);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(GPIO_NUM_18, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    i2c_master_bus_config_t b = {};
    b.i2c_port = I2C_NUM_0, b.sda_io_num = GPIO_NUM_16, b.scl_io_num = GPIO_NUM_15, b.clk_source = I2C_CLK_SRC_DEFAULT, b.glitch_ignore_cnt = 7;
    b.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    i2c_device_config_t d = {};
    d.dev_addr_length = I2C_ADDR_BIT_LEN_7, d.device_address = 0x38, d.scl_speed_hz = 400000;
    if (i2c_new_master_bus(&b, &bus) == ESP_OK && i2c_master_bus_add_device(bus, &d, &s_dev) == ESP_OK) xTaskCreatePinnedToCore(run, "touch", 3584, nullptr, 9, nullptr, 0);
}
}
