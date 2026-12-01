// The CYD's own radios, lent to the Cardputer: a second Wi-Fi (scans, and the packet monitor on the
// upper channels while the Cardputer takes the lower ones) and Classic Bluetooth (which the S3 lacks).
#pragma once
#include <stdint.h>
void radio_cmd(uint8_t mode, uint8_t lo, uint8_t hi);
uint8_t radio_mode();               // RC_*
void radio_poll();                 // from the main loop: sends what was found
void radio_send(uint8_t type, const void *p, int n);   // provided by main.cpp
