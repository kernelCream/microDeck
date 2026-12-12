// NM-CYD-C5, the capacitive-touch version (ESP32-C5, 16 MB flash, 8 MB PSRAM). The published
// schematic is the resistive board; these pins come from this board's factory self-test firmware.
#pragma once
#define PIN_SCK 6
#define PIN_MOSI 7
#define PIN_LCD_CS 5
#define PIN_LCD_DC 4
#define PIN_LCD_BL 25
#define PIN_TP_SDA 24       // CST816D capacitive touch, I2C address 0x15
#define PIN_TP_SCL 23
#define TP_ADDR 0x15
#define PIN_SPK 26          // speaker amplifier (square-wave tones from LEDC)
#define PIN_BOOT 28         // the BOOT key (low when pressed)
#define PIN_CN1_SDA 2       // the 4-pin I2C header (IO2 SDA, IO3 SCL): an add-on motion sensor for tilt
#define PIN_CN1_SCL 3       // (IO8/9/10/13 are the microSD card on this board)

#define SW 320          // the screen, landscape
#define SH 240
