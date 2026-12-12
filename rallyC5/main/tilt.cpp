#include "tilt.h"
#include "board.h"
#include "driver/gpio.h"
#include "rom/ets_sys.h"
#include "esp_log.h"
#include <stdint.h>
#include <initializer_list>

namespace tilt {
namespace {

enum Kind { NONE, MPU, QMI, LIS, ADXL };
Kind s_kind = NONE;
uint8_t s_addr;

// ---- software I2C (open drain; CN1 has pull-ups on the board), about 100 kHz
inline void sda(int v) { gpio_set_level((gpio_num_t)PIN_CN1_SDA, v); }
inline void scl(int v) { gpio_set_level((gpio_num_t)PIN_CN1_SCL, v); }
inline int sda_in() { return gpio_get_level((gpio_num_t)PIN_CN1_SDA); }
inline void d() { ets_delay_us(4); }

void start() { sda(1); scl(1); d(); sda(0); d(); scl(0); d(); }
void stop() { sda(0); d(); scl(1); d(); sda(1); d(); }
bool wbyte(uint8_t b)
{
    for (int i = 7; i >= 0; i--) { sda((b >> i) & 1); d(); scl(1); d(); scl(0); }
    sda(1); d(); scl(1); d();
    bool ack = !sda_in();
    scl(0); d();
    return ack;
}
uint8_t rbyte(bool ack)
{
    uint8_t b = 0;
    sda(1);
    for (int i = 0; i < 8; i++) { d(); scl(1); d(); b = (uint8_t)(b << 1 | sda_in()); scl(0); }
    sda(ack ? 0 : 1); d(); scl(1); d(); scl(0); sda(1); d();
    return b;
}
bool wreg(uint8_t a, uint8_t r, uint8_t v)
{
    start();
    bool ok = wbyte(a << 1) && wbyte(r) && wbyte(v);
    stop();
    return ok;
}
bool rregs(uint8_t a, uint8_t r, uint8_t *out, int n)
{
    start();
    if (!wbyte(a << 1) || !wbyte(r)) { stop(); return false; }
    start();
    if (!wbyte(a << 1 | 1)) { stop(); return false; }
    for (int i = 0; i < n; i++) out[i] = rbyte(i < n - 1);
    stop();
    return true;
}
int rreg(uint8_t a, uint8_t r)
{
    uint8_t v;
    return rregs(a, r, &v, 1) ? v : -1;
}

}  // namespace

bool init()
{
    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << PIN_CN1_SDA) | (1ULL << PIN_CN1_SCL);
    io.mode = GPIO_MODE_INPUT_OUTPUT_OD;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io);
    sda(1); scl(1);
    ets_delay_us(50);
    for (uint8_t a : {0x68, 0x69}) {
        int w = rreg(a, 0x75);
        if (w == 0x68 || w == 0x70 || w == 0x71 || w == 0x73 || w == 0x19) {
            s_kind = MPU, s_addr = a;
            wreg(a, 0x6B, 0x01);   // awake, gyro clock
            wreg(a, 0x1C, 0x00);   // +-2 g
            break;
        }
    }
    if (s_kind == NONE)
        for (uint8_t a : {0x6B, 0x6A}) {
            if (rreg(a, 0x00) == 0x05) {
                s_kind = QMI, s_addr = a;
                wreg(a, 0x02, 0x60);   // CTRL1: address auto-increment
                wreg(a, 0x03, 0x05);   // CTRL2: accel +-2 g, 117 Hz
                wreg(a, 0x08, 0x01);   // CTRL7: accel on
                break;
            }
        }
    if (s_kind == NONE)
        for (uint8_t a : {0x19, 0x18}) {
            if (rreg(a, 0x0F) == 0x33) {
                s_kind = LIS, s_addr = a;
                wreg(a, 0x20, 0x57);   // 100 Hz, xyz on
                wreg(a, 0x23, 0x08);   // high resolution
                break;
            }
        }
    if (s_kind == NONE && rreg(0x53, 0x00) == 0xE5) {
        s_kind = ADXL, s_addr = 0x53;
        wreg(0x53, 0x31, 0x08);   // full resolution
        wreg(0x53, 0x2D, 0x08);   // measure
    }
    ESP_LOGI("tilt", "motion sensor on CN1: %s", name());
    return s_kind != NONE;
}

bool ok() { return s_kind != NONE; }

const char *name()
{
    switch (s_kind) {
        case MPU: return "MPU-6050/6500";
        case QMI: return "QMI8658";
        case LIS: return "LIS3DH";
        case ADXL: return "ADXL345";
        default: return "none";
    }
}

bool read(float *ax, float *ay, float *az)
{
    uint8_t b[6];
    int16_t x, y, z;
    switch (s_kind) {
        case MPU:
            if (!rregs(s_addr, 0x3B, b, 6)) return false;
            x = (int16_t)(b[0] << 8 | b[1]), y = (int16_t)(b[2] << 8 | b[3]), z = (int16_t)(b[4] << 8 | b[5]);
            break;
        case QMI:
            if (!rregs(s_addr, 0x35, b, 6)) return false;
            x = (int16_t)(b[1] << 8 | b[0]), y = (int16_t)(b[3] << 8 | b[2]), z = (int16_t)(b[5] << 8 | b[4]);
            break;
        case LIS:
            if (!rregs(s_addr, 0x28 | 0x80, b, 6)) return false;
            x = (int16_t)(b[1] << 8 | b[0]), y = (int16_t)(b[3] << 8 | b[2]), z = (int16_t)(b[5] << 8 | b[4]);
            break;
        case ADXL:
            if (!rregs(s_addr, 0x32, b, 6)) return false;
            x = (int16_t)(b[1] << 8 | b[0]), y = (int16_t)(b[3] << 8 | b[2]), z = (int16_t)(b[5] << 8 | b[4]);
            break;
        default: return false;
    }
    *ax = x, *ay = y, *az = z;
    return true;
}

}  // namespace tilt
