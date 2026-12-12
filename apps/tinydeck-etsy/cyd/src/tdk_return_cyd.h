// TinyDeck Home: the way back, for the CYD side of every firmware (Arduino). Feed it every byte that
// arrives from the Cardputer; when it hears "!TDHOME!" it restarts into TinyDeck Home.
#pragma once
#include <Arduino.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"

static inline void tdk_home_feed(uint8_t c)
{
    static const char M[] = "!TDHOME!";
    static uint8_t k = 0;
    if (c == (uint8_t)M[k]) {
        if (++k < 8) return;
        k = 0;
        const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (home && home != esp_ota_get_running_partition()) {
            esp_ota_set_boot_partition(home);
            delay(20);
            ESP.restart();
        }
    } else k = c == '!' ? 1 : 0;
}

// Started from one of Home's slots: the next start (power on, a crash) goes to Home, not straight back
// here: at power on, the screen would show this app until the Cardputer's Home sent it back. (Home
// points the CYD at an app each time it starts one.)
static inline bool tdk_boot_home_next()
{
    const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (home && run && home != run && esp_ota_get_boot_partition() != home) esp_ota_set_boot_partition(home);
    return true;
}
static const bool tdk_boot_home_next_done = tdk_boot_home_next();
