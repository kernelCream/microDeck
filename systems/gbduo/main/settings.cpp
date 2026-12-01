#include "settings.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <string.h>

static const uint32_t VERSION = 4;   // 4: touch calibration taken on a mirrored picture is dropped
Settings g_set;

static void defaults()
{
    memset(&g_set, 0, sizeof g_set);
    g_set.version = VERSION;
    g_set.scale = SC_SMOOTH;
    g_set.volume = 6;
    g_set.lcd_bright = 70;
    g_set.cyd_bright = 70;
    g_set.cyd_on = 1;
}

void settings_load()
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    defaults();
    nvs_handle_t h;
    if (nvs_open("gbduo", NVS_READONLY, &h) != ESP_OK) return;
    Settings s;
    size_t n = sizeof s;
    if (nvs_get_blob(h, "set", &s, &n) == ESP_OK && n == sizeof s && s.version == VERSION) g_set = s;
    nvs_close(h);
    if (g_set.scale >= SC_COUNT) g_set.scale = SC_SMOOTH;
    g_set.last_rom[sizeof g_set.last_rom - 1] = 0;
}

void settings_save()
{
    nvs_handle_t h;
    if (nvs_open("gbduo", NVS_READWRITE, &h) != ESP_OK) return;
    Settings old;
    size_t n = sizeof old;
    if (nvs_get_blob(h, "set", &old, &n) != ESP_OK || n != sizeof old || memcmp(&old, &g_set, sizeof old)) {
        nvs_set_blob(h, "set", &g_set, sizeof g_set);
        nvs_commit(h);
    }
    nvs_close(h);
}
