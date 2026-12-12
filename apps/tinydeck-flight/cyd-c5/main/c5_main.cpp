// TinyDeck Flight on the CYD-C5: runs ../cyd/src's setup() and loop() as Arduino would. The USB port is a
// console for tests (the link to the Cardputer is UART0): "tap X Y".
#include <Arduino.h>
#include "nvs_flash.h"
#include "cyd_c5_board.h"
#include <stdio.h>

void setup();
void loop();

extern "C" void usb_command(const char *line)
{
    int x, y;
    if (sscanf(line, "tap %d %d", &x, &y) == 2) {
        c5_fake_x() = x, c5_fake_y() = y;
        c5_fake_until() = millis() + 120;
    }
}

static void loop_task(void *)
{
    setup();
    for (;;) loop();
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    usb_link_start();
    xTaskCreate(loop_task, "loopTask", 16384, nullptr, 1, nullptr);
}
