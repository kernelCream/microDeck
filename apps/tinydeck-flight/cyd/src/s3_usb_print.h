// The CYD-S3 benchmark build (env bench-s3) includes this into every file: printf goes to the board's USB
// (main.cpp's usb_printf), since UART0, where printf would go, is the link to the Cardputer.
#pragma once
#include <stdio.h>
#ifdef __cplusplus
extern "C" int usb_printf(const char *f, ...);
#else
int usb_printf(const char *f, ...);
#endif
#define printf usb_printf
