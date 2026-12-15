// M5Stack Cardputer ADV pins (from the M5 sources, checked on this device by SnakeByte and NucleoOS).
#pragma once

// ST7789V2 135x240, used as 240x135 landscape
#define PIN_LCD_SCLK 36
#define PIN_LCD_MOSI 35
#define PIN_LCD_DC   34
#define PIN_LCD_CS   37
#define PIN_LCD_RST  33
#define PIN_LCD_BL   38

// I2C: TCA8418 keyboard (0x34)
#define PIN_I2C_SDA 8
#define PIN_I2C_SCL 9
#define I2C_ADDR_KBD 0x34

#define PIN_BTN_G0  0
#define PIN_BAT_ADC 10   // battery / 2

// The Grove port (HY2.0-4P): the GPS module's TX goes to one of these (the app finds which)
#define PIN_GROVE_1 1
#define PIN_GROVE_2 2

#define LCD_W 240
#define LCD_H 135

// The top screen (CYD-S3) on the EXT header: G3 -> its RX, G4 <- its TX
#define PIN_CYD_TX 3
#define PIN_CYD_RX 4
