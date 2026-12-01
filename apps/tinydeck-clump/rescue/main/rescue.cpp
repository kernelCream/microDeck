// CYD Rescue: a Cardputer-only app that gets a stuck CYD back to TinyDeck Home. It keeps saying
// "!TDHOME!" down the link (the words every CYD program listens for); a CYD program that keeps
// restarting hears it as soon as it starts listening, and goes home. It watches for Home's answer.
#include "board.h"
#include "hw.h"
#include "lcd.h"
#include "ui.h"
#include "tdk_return.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const uart_port_t PORT = UART_NUM_1;
static uint16_t *s_fb;
static void push() { for (int y = 0; y < 135; y += 27) lcd::push(s_fb + y * 240, y, 27); }

extern "C" void app_main()
{
    tdk_return_start();
    hw::init();
    lcd::init();
    lcd::brightness(80);
    s_fb = (uint16_t *)heap_caps_malloc(240 * 135 * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    esp_ota_mark_app_valid_cancel_rollback();
    uart_config_t cfg = {};
    cfg.baud_rate = CYD_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 2048, 2048, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    int64_t t0 = esp_timer_get_time();
    uint32_t heard = 0, home_frames = 0;
    uint8_t last = 0;
    for (;;) {
        for (int k = 0; k < 4; k++) uart_write_bytes(PORT, "!TDHOME!", 8);
        uint8_t rx[256];
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            heard++;
            if (last == 0xA5 && rx[i] == 0x48) home_frames++;   // TinyDeck Home's link talking
            last = rx[i];
        }
        float t = (esp_timer_get_time() - t0) / 1e6f;
        // the screen
        for (int i = 0; i < 240 * 135; i++) s_fb[i] = 0x2A18;
        Surf sf{s_fb, 240, 0, 135, true};
        ui::text(sf, 8, 20, "CYD Rescue", 0xFFD040, 2);
        char b[64];
        snprintf(b, sizeof b, "calling the CYD home... %.0f s", t);
        ui::text(sf, 8, 46, b, 0xFFFFFF, 1);
        snprintf(b, sizeof b, "bytes heard from it: %u", (unsigned)heard);
        ui::text(sf, 8, 66, b, 0xC0D0E0, 1);
        if (home_frames > 2) {
            ui::text(sf, 8, 92, "The CYD is in Home again!", 0x80FF90, 1);
            ui::text(sf, 8, 112, "Hold G0 (2 s) to go back to Home.", 0xFFFFFF, 0);
        } else {
            ui::text(sf, 8, 92, "If it doesn't answer in a minute,", 0xFFB0A0, 0);
            ui::text(sf, 8, 106, "unplug the CYD's power and plug it", 0xFFB0A0, 0);
            ui::text(sf, 8, 120, "back in while this keeps calling.", 0xFFB0A0, 0);
        }
        push();
    }
}
