// Core 2's board: Hosyond's ESP32-S3 with a 2.8" ILI9341V IPS panel and FT6336G touch (home/tinydeck-home/cyd/S3.md).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "core1.h"

namespace panel { void init(); void off(); }                 // panel.cpp; the picture itself is disp:: (os/ui/wm.h)
namespace touch { void start(); }                            // touch.cpp
namespace wire { c1::Port *open(); void sleep_until_heard(); void quiet(); }   // link.cpp
namespace usb { void open(); void write(const char *s, size_t n); int read(char *b, size_t n); }   // usb.cpp: the serial console; read waits
namespace sdvfs { void init(); }                             // card_vfs.cpp
namespace dev {                                              // port_esp.cpp
bool mount_root();
bool installed();                                            // false: run from one of microDeck Home's slots
uint8_t nvs_u8(const char *key, uint8_t dflt);               // what Home learned about this board (NVS "cyds3")
void set_nvs_u8(const char *key, uint8_t v);
}
