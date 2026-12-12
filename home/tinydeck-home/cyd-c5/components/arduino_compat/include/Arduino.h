// The Arduino calls the CYD-side sources make, on plain ESP-IDF, so the same files build for the
// classic CYD (Arduino 2, PlatformIO) and the CYD-C5 (ESP-IDF 5.5). Only what those sources use.
//
// Serial is the link: UART0 on IO11 (TX) / IO12 (RX), the board's UART connector. For testing without
// a Cardputer, link frames can also come in over the USB port (see usb_link_* below).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "rom/ets_sys.h"
#include "driver/gpio.h"

#define ARDUINO_COMPAT 1
#define HIGH 1
#define LOW 0
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#ifndef constrain
#define constrain(a, lo, hi) ((a) < (lo) ? (lo) : ((a) > (hi) ? (hi) : (a)))
#endif

static inline uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
static inline uint32_t micros() { return (uint32_t)esp_timer_get_time(); }
static inline void delayMicroseconds(uint32_t us) { ets_delay_us(us); }
static inline void delay(uint32_t ms)
{
    TickType_t t = pdMS_TO_TICKS(ms);
    vTaskDelay(t ? t : 1);
}
void pinMode(int pin, int mode);
static inline void digitalWrite(int pin, int v) { gpio_set_level((gpio_num_t)pin, v); }
static inline int digitalRead(int pin) { return gpio_get_level((gpio_num_t)pin); }
static inline void setCpuFrequencyMhz(int) {}   // 240 MHz from sdkconfig
uint32_t getCpuFrequencyMhz();
uint32_t getApbFrequency();
uint32_t getXtalFrequencyMhz();
float temperatureRead();

class HardwareSerial {
public:
    void setRxBufferSize(size_t n) { _rxsize = n; }
    void begin(uint32_t baud);
    int available();
    int read();
    size_t write(const uint8_t *p, size_t n);
    void flush();
    void setPins(int rx, int tx);   // the link's pins (the C5's GPIO matrix: any GPIO, either way round)
    int rxPin() const { return _rx; }
    int txPin() const { return _tx; }
    uint32_t rxBytes() const { return _rxbytes; }

private:
    int _rx = 12, _tx = 11;
    uint32_t _rxbytes = 0;
    size_t _rxsize = 4096;
    bool _ok = false;
    uint8_t _cache[256];
    int _cpos = 0, _clen = 0;
};
extern HardwareSerial Serial;

// the USB port as a second link (tests from the PC): bytes from it are read after the UART's, and
// once a link frame has come in that way, everything written to the link goes out there too
void usb_link_start();
bool usb_link_active();
void usb_link_mute(bool m);   // hold the link's copy to USB back (while a screenshot goes out)

enum FlashMode_t { FM_QIO, FM_QOUT, FM_DIO, FM_DOUT, FM_FAST_READ, FM_SLOW_READ, FM_UNKNOWN };
struct EspClass {
    const char *getChipModel();
    uint32_t getFreeHeap();
    uint32_t getMinFreeHeap();
    uint64_t getEfuseMac();
    FlashMode_t getFlashChipMode();
    uint32_t getFlashChipSpeed();
    uint32_t getFlashChipSize();
    uint32_t getPsramSize();
    uint32_t getSketchSize();
    const char *getSdkVersion();
    void restart() { esp_restart(); }
};
extern EspClass ESP;
