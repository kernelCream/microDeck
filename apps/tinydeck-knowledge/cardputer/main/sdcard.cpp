#include "sdcard.h"
#include "board.h"
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include <sys/stat.h>

static const char *TAG = "sd";

namespace sdcard {

static bool s_ok;
static sdmmc_card_t *s_card;

bool mount()
{
    if (s_ok) return true;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;   // 20 MHz: some cards refuse the high-speed switch
    spi_bus_config_t bus = {};
    bus.mosi_io_num = PIN_SD_MOSI;
    bus.miso_io_num = PIN_SD_MISO;
    bus.sclk_io_num = PIN_SD_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 16384;
    static bool bus_ok = false;
    if (!bus_ok) bus_ok = spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO) == ESP_OK;
    if (!bus_ok) return false;
    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.gpio_cs = (gpio_num_t)PIN_SD_CS;
    dev.host_id = SPI3_HOST;
    esp_vfs_fat_sdmmc_mount_config_t mc = {};
    mc.format_if_mount_failed = false;
    mc.max_files = 16;   // the encyclopedia keeps 8 open, and the library reads beside it
    mc.allocation_unit_size = 16 * 1024;
    esp_err_t e = esp_vfs_fat_sdspi_mount(SD_MOUNT, &host, &dev, &mc, &s_card);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "mount failed: %s", esp_err_to_name(e));
        return false;
    }
    s_ok = true;
    mkdirs();
    return true;
}

bool mounted() { return s_ok; }

bool info(uint64_t *total, uint64_t *free_bytes, int *type)
{
    if (!s_ok || !s_card) return false;
    *type = (s_card->ocr & (1 << 30)) ? 2 : 1;   // CCS: SDHC / SDXC
    return esp_vfs_fat_info(SD_MOUNT, total, free_bytes) == ESP_OK;
}

void mkdirs()
{
    mkdir("/sd/knowledge", 0777);
    mkdir("/sd/notes", 0777);
}

}  // namespace sdcard
