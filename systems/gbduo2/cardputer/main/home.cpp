#include "home.h"
#include "emu.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace home {
namespace {

const esp_partition_t *partition()
{
    const esp_partition_t *h = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    return h && h != esp_ota_get_running_partition() ? h : nullptr;
}

void task(void *)
{
    int held = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (gpio_get_level(GPIO_NUM_0) == 0) {
            held += 50;
            if (held >= 2000) go();
        } else held = 0;
    }
}

}  // namespace

bool present() { return partition() != nullptr; }

int link_baud()
{
    nvs_handle_t h;
    uint8_t kind = 0;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &kind); nvs_close(h); }
    return kind == 2 ? 5000000 : 2000000;
}

void start()
{
    const esp_partition_t *h = partition();
    if (!h) return;
    esp_ota_set_boot_partition(h);   // the next start (reset, power cycle) is Home
    xTaskCreate(task, "home", 3072, nullptr, 3, nullptr);
}

void go()
{
    const esp_partition_t *h = partition();
    if (!h) return;
    emu::stop();   // the battery save and play time, written now
    if (uart_is_driver_installed(UART_NUM_1)) {   // the CYD restarts into Home when it hears this
        for (int k = 0; k < 3; k++) {
            uart_write_bytes(UART_NUM_1, "!TDHOME!", 8);
            uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    esp_ota_set_boot_partition(h);
    esp_restart();
}

}  // namespace home
