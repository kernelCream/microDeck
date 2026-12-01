// Switching the TinyDeck to another firmware: both chips boot the app's partition. The way back is
// built into every app: hold G0 (see shared/tdk_return.h).
#include "app.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace launch {

static const esp_partition_t *slot(int id)
{
    if (id < 0 || id >= A_COUNT || !APPS[id].cp_slot) return nullptr;
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, APPS[id].cp_slot);
}

bool installed(int id)
{
    const esp_partition_t *p = slot(id);
    if (!p) return false;
    // an empty slot reads as erased flash; an app starts with the image magic 0xE9
    uint8_t m = 0;
    esp_partition_read(p, 0, &m, 1);
    return m == 0xE9;
}

// The built-in firmwares whose CYD half now comes from the card (the CYD's flash went to GBDuo 2's
// cartridges): the file under /sd/tinydeck/cyd/.
const char *cyd_file(int id)
{
    switch (id) {
        case A_FLIGHT: return "flight";
        case A_GROOVE: return "groove";
        case A_SNAKEBYTE: return "mirror";   // SnakeByte's second screen is cyd-mirror
        default: return nullptr;
    }
}

void app(int id, bool cyd)
{
    const esp_partition_t *p = slot(id);
    if (!p || !installed(id)) { toast(2, "Not installed on this TinyDeck"); return; }
    // the CYD first (it says when it's ready), then us
    if (cyd && lnk::cyd_alive()) {
        uint8_t a = (uint8_t)id;
        int got;
        lnk::take_launch_ok(&got);
        for (int tries = 0; tries < 15; tries++) {
            lnk::send(L_LAUNCH, &a, 1);
            vTaskDelay(pdMS_TO_TICKS(100));
            if (lnk::take_launch_ok(&got) && got == id) break;
        }
    }
    // a slot can hold more than one thing : say which
    {
        nvs_handle_t h;
        if (nvs_open("tdk", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "mode", APPS[id].mode); nvs_commit(h); nvs_close(h); }
    }
    if (esp_ota_set_boot_partition(p) != ESP_OK) { toast(2, "Could not switch"); return; }
    ESP_LOGI("launch", "restarting into %s", APPS[id].name);
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_restart();
}

}  // namespace launch
