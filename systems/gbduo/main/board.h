// M5Stack Cardputer ADV pins (from the M5 sources, checked on this device by SnakeByte and NucleoOS),
// and the CYD second screen on the EXT header.
#pragma once

// ST7789V2 135x240, used as 240x135 landscape
#define PIN_LCD_SCLK 36
#define PIN_LCD_MOSI 35
#define PIN_LCD_DC   34
#define PIN_LCD_CS   37
#define PIN_LCD_RST  33
#define PIN_LCD_BL   38

// I2C: TCA8418 keyboard (0x34) and ES8311 codec (0x18)
#define PIN_I2C_SDA 8
#define PIN_I2C_SCL 9
#define I2C_ADDR_KBD   0x34
#define I2C_ADDR_CODEC 0x18

// I2S to the ES8311 (it takes its master clock from BCLK)
#define PIN_I2S_BCLK 41
#define PIN_I2S_WS   43
#define PIN_I2S_DOUT 42

// microSD on its own SPI bus
#define PIN_SD_SCLK 40
#define PIN_SD_MISO 39
#define PIN_SD_MOSI 14
#define PIN_SD_CS   12

#define PIN_BTN_G0  0
#define PIN_BAT_ADC 10   // battery / 2

// CYD (ESP32-2432S028) on the EXT header: G3 -> CYD RXD, G4 <- CYD TXD, 2 Mbaud panel link
#define PIN_CYD_TX 3
#define PIN_CYD_RX 4
#define CYD_BAUD   2000000

#define LCD_W 240
#define LCD_H 135
#define CYD_W 320
#define CYD_H 240

// Where things live on the card
#define SD_MOUNT   "/sd"
#define DIR_HOME   "/sd/gbduo"
#define DIR_SAVES  "/sd/gbduo/saves"
#define DIR_GUIDES "/sd/gbduo/guides"
#define DIR_ART    "/sd/gbduo/art"
