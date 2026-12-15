// TinyDeck Home: the way back, for the Cardputer side of every firmware (ESP-IDF).
// Hold G0 for 2 seconds: the CYD is told to go home too, then this chip restarts into TinyDeck Home.
// A restart or power cycle also lands in Home: the next boot is pointed back at it as soon as the
// app starts (the app keeps running until then).
// Does nothing when the firmware was flashed on its own (then it is the factory app itself).
#pragma once
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// The link's speed. Home writes which top screen it saw (NVS "tdk"/"cydkind", 2 = a CYD-S3) as it starts an
// app; the app's Core 1 half then runs the link at the speed its Core 2 half uses: 5 Mbaud on the CYD-S3
// (cyds3::LINK_BAUD), 2 Mbaud on the classic CYD.
#define TDK_BAUD_CLASSIC 2000000
#define TDK_BAUD_S3 5000000
static inline bool tdk_core2_is_s3(void)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open("tdk", NVS_READONLY, &h);
    if (e == ESP_ERR_NVS_NOT_INITIALIZED && nvs_flash_init() == ESP_OK) e = nvs_open("tdk", NVS_READONLY, &h);
    uint8_t kind = 0;
    if (e == ESP_OK) { nvs_get_u8(h, "cydkind", &kind); nvs_close(h); }
    return kind == 2;
}
static inline int tdk_link_baud(void) { return tdk_core2_is_s3() ? TDK_BAUD_S3 : TDK_BAUD_CLASSIC; }

static inline const esp_partition_t *tdk_home_partition()
{
    const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    return home && home != esp_ota_get_running_partition() ? home : NULL;
}

static inline void tdk_go_home(void)
{
    const esp_partition_t *home = tdk_home_partition();
    if (!home) return;
    if (uart_is_driver_installed(UART_NUM_1)) {   // the CYD link: its firmware restarts into Home when it hears this
        for (int k = 0; k < 3; k++) {
            uart_write_bytes(UART_NUM_1, "!TDHOME!", 8);
            uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    esp_ota_set_boot_partition(home);
    esp_restart();
}

// Writer: the app is asked first (tdk_home_req 1), keeps the work safe, answers 2; then home.
static volatile int tdk_home_req = 0;
static void tdk_return_task(void *arg)
{
    (void)arg;
    int held = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (gpio_get_level(GPIO_NUM_0) == 0) {
            held += 50;
            if (held >= 2000) {
                tdk_home_req = 1;
                for (int i = 0; i < 60 && tdk_home_req != 2; i++) vTaskDelay(pdMS_TO_TICKS(50));
                tdk_go_home();
            }
        } else held = 0;
    }
}

static inline void tdk_return_start(void)
{
    const esp_partition_t *home = tdk_home_partition();
    if (!home) return;
    esp_ota_set_boot_partition(home);   // the next start (reset, power cycle) is Home
    gpio_set_direction(GPIO_NUM_0, GPIO_MODE_INPUT);
    gpio_set_pull_mode(GPIO_NUM_0, GPIO_PULLUP_ONLY);
    xTaskCreate(tdk_return_task, "tdkhome", 3072, NULL, 3, NULL);
}
