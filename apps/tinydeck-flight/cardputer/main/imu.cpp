// BMI270 on the Cardputer ADV (I2C 0x68 or 0x69): the accelerometer as a tilt yoke.
// Start-up follows Bosch's datasheet: soft reset, upload the 8 KB configuration, enable the
// accelerometer at 100 Hz, +-2 g.
#include "imu.h"
#include "hw.h"
#include "bmi270_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>
#include <initializer_list>

static const char *TAG = "imu";

namespace imu {
namespace {

i2c_master_dev_handle_t s_dev;
bool s_ok;
float s_ax, s_ay, s_az;   // filtered, in g

bool wr(uint8_t reg, uint8_t v)
{
    uint8_t b[2] = {reg, v};
    for (int i = 0; i < 3; i++)
        if (i2c_master_transmit(s_dev, b, 2, 50) == ESP_OK) return true;
    return false;
}

bool rd(uint8_t reg, uint8_t *out, size_t n) { return i2c_master_transmit_receive(s_dev, &reg, 1, out, n, 50) == ESP_OK; }

}  // namespace

bool init()
{
    for (uint8_t addr : {0x68, 0x69}) {
        s_dev = hw::i2c_dev(addr);
        uint8_t id = 0;
        if (s_dev && rd(0x00, &id, 1) && id == 0x24) break;
        s_dev = nullptr;
    }
    if (!s_dev) { ESP_LOGW(TAG, "no BMI270: tilt control off"); return false; }
    wr(0x7E, 0xB6);   // soft reset
    vTaskDelay(pdMS_TO_TICKS(5));
    wr(0x7C, 0x00);   // advanced power save off, for the upload
    vTaskDelay(pdMS_TO_TICKS(2));
    wr(0x59, 0x00);   // INIT_CTRL: start of the configuration load
    static uint8_t chunk[33];
    const size_t CH = 32;
    for (size_t off = 0; off < sizeof BMI270_CONFIG; off += CH) {
        size_t n = sizeof BMI270_CONFIG - off < CH ? sizeof BMI270_CONFIG - off : CH;
        uint16_t word = (uint16_t)(off / 2);
        wr(0x5B, (uint8_t)(word & 0x0F));
        wr(0x5C, (uint8_t)(word >> 4));
        chunk[0] = 0x5E;   // INIT_DATA
        memcpy(chunk + 1, BMI270_CONFIG + off, n);
        if (i2c_master_transmit(s_dev, chunk, n + 1, 100) != ESP_OK) { ESP_LOGW(TAG, "config upload failed"); return false; }
    }
    wr(0x59, 0x01);
    vTaskDelay(pdMS_TO_TICKS(25));
    uint8_t st = 0;
    rd(0x21, &st, 1);
    if ((st & 0x0F) != 0x01) { ESP_LOGW(TAG, "BMI270 init status %02x", st); return false; }
    wr(0x7D, 0x04);   // accelerometer on
    wr(0x40, 0xA8);   // 100 Hz, normal filter
    wr(0x41, 0x00);   // +-2 g
    wr(0x7C, 0x02);
    s_ok = true;
    ESP_LOGI(TAG, "BMI270 ready: tilt control available");
    return true;
}

bool ok() { return s_ok; }

bool read(float *ax, float *ay, float *az)
{
    if (!s_ok) return false;
    uint8_t b[6];
    if (!rd(0x0C, b, 6)) return false;
    float x = (int16_t)(b[0] | b[1] << 8) / 16384.0f;
    float y = (int16_t)(b[2] | b[3] << 8) / 16384.0f;
    float z = (int16_t)(b[4] | b[5] << 8) / 16384.0f;
    s_ax += (x - s_ax) * 0.25f;
    s_ay += (y - s_ay) * 0.25f;
    s_az += (z - s_az) * 0.25f;
    *ax = s_ax;
    *ay = s_ay;
    *az = s_az;
    return true;
}

}  // namespace imu
