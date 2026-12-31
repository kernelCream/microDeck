#include "hw.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include <errno.h>

namespace sd {
static sdmmc_card_t *s_card;

int mount()
{
    if (s_card) return 0;
    static bool bus;
    if (!bus) {
        spi_bus_config_t b = {};
        b.mosi_io_num = PIN_SD_MOSI, b.miso_io_num = PIN_SD_MISO, b.sclk_io_num = PIN_SD_SCLK, b.quadwp_io_num = b.quadhd_io_num = -1;
        b.max_transfer_sz = 8192;
        bus = spi_bus_initialize(SPI3_HOST, &b, SPI_DMA_CH_AUTO) == ESP_OK;
        if (!bus) return -EIO;
    }
    sdmmc_host_t h = SDSPI_HOST_DEFAULT();
    h.slot = SPI3_HOST;
    h.max_freq_khz = SDMMC_FREQ_DEFAULT;   // 20 MHz: some cards refuse to go faster this way
    sdspi_device_config_t d = SDSPI_DEVICE_CONFIG_DEFAULT();
    d.gpio_cs = (gpio_num_t)PIN_SD_CS, d.host_id = SPI3_HOST;
    esp_vfs_fat_sdmmc_mount_config_t m = {};
    m.max_files = 12;
    m.allocation_unit_size = 16 * 1024;
    const esp_err_t e = esp_vfs_fat_sdspi_mount("/sd", &h, &d, &m, &s_card);
    if (e == ESP_OK) { ESP_LOGI("card", "%s, %llu MB", s_card->cid.name, (unsigned long long)s_card->csd.capacity * s_card->csd.sector_size >> 20); return 0; }
    s_card = nullptr;
    return e == ESP_FAIL ? -EINVAL : -ENODEV;   // not a file system it reads; no card
}
int umount()
{
    if (!s_card) return -EINVAL;
    esp_vfs_fat_sdcard_unmount("/sd", s_card);
    s_card = nullptr;
    return 0;
}
bool mounted() { return s_card != nullptr; }
bool still_there() { return s_card && sdmmc_get_status(s_card) == ESP_OK; }
int info(uint64_t *total, uint64_t *freeb) { return !s_card ? -ENODEV : esp_vfs_fat_info("/sd", total, freeb) == ESP_OK ? 0 : -EIO; }
}
