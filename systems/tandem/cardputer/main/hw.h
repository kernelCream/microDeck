// Core 1's hardware, a small piece each: hw.cpp (I2C, keyboard, battery, motion), lcd.cpp, sound.cpp, card.cpp,
// grove.cpp (GPS), radio.cpp (mon0).
#pragma once
#include <functional>
#include <stddef.h>
#include <stdint.h>
#include <vector>
#include "driver/i2c_master.h"

// M5Stack Cardputer ADV
enum { PIN_LCD_SCLK = 36, PIN_LCD_MOSI = 35, PIN_LCD_DC = 34, PIN_LCD_CS = 37, PIN_LCD_RST = 33, PIN_LCD_BL = 38,
       PIN_SDA = 8, PIN_SCL = 9, PIN_I2S_BCLK = 41, PIN_I2S_WS = 43, PIN_I2S_DOUT = 42,
       PIN_SD_SCLK = 40, PIN_SD_MISO = 39, PIN_SD_MOSI = 14, PIN_SD_CS = 12,
       PIN_G0 = 0, PIN_GROVE_1 = 1, PIN_GROVE_2 = 2, PIN_LINK_TX = 3, PIN_LINK_RX = 4 };

namespace hw {
uint32_t millis();
void init();
i2c_master_dev_handle_t i2c(uint8_t addr);
std::vector<uint8_t> i2c_scan();
void keys(const std::function<void(uint64_t)> &out);    // looks at the keyboard; out gets what's held after each change
bool g0();
float battery_volts();
int battery_pct();                                      // -1 unknown
bool usb();                                             // a computer at the other end of the USB cable
bool imu_init();
bool imu_read(int16_t mg[3], int16_t ddps[3]);          // thousandths of g, tenths of a degree a second
void sleep_parts();                                     // before deep sleep
}

namespace lcd {
void init();
bool draw(const uint8_t *piece, size_t n);              // bus::encode's; false when it makes no sense
void message(const char *title, const char *text);      // Core 1's own words
bool tend(char *said, size_t n);                        // now and then: is the panel still on? True when it wasn't, and all of it wants drawing
void report(char *said, size_t n);                      // what the panel answered at the start
void light(int pct);
void rate(int refresh, int hz);   // the panel's C6h, and the light's pulses a second (0: as measured)
void follow();                    // often: keeps the light in step with the panel
void off();
}

namespace sound {
void init();
void volume(int pct);
void tone(int hz, int ms);
int pcm_open(int rate);                                 // 0 or -errno
void pcm(const int16_t *s, size_t n);
uint32_t pcm_played();
uint32_t pcm_room();
void pcm_close();
int groove(bool on, std::function<void(uint8_t, const void *, size_t)> out);
void groove_tick();
}

namespace sd {
int mount();
int umount();
bool mounted();
bool still_there();                                     // asks the card
int info(uint64_t *total, uint64_t *freeb);
}

namespace grove {
void init(std::function<void(int pin, int baud, bool locked, const uint8_t *p, size_t n)> out);
void gps(bool on);
}

namespace radio {   // listening only: this chip's radio never sends anything
struct Frame { uint32_t us; int8_t rssi; uint8_t channel, rate; uint16_t len, cap; };
void init(std::function<void(const Frame &, const uint8_t *)> out);
int monitor(bool on, int channel, int snap);            // channel 0: goes round all of them
void tick();
void stat(uint32_t *seen, uint32_t *dropped, int *channel);
bool on();
}
