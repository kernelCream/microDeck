#include "board.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include <stdio.h>

namespace usb {
void open()
{
    usb_serial_jtag_driver_config_t u = {.tx_buffer_size = 4096, .rx_buffer_size = 1024};
    usb_serial_jtag_driver_install(&u);
}
void write(const char *s, size_t n)
{
    if (!usb_serial_jtag_is_driver_installed()) fwrite(s, 1, n, stdout);
    else if (usb_serial_jtag_is_connected()) usb_serial_jtag_write_bytes(s, n, pdMS_TO_TICKS(100));
}
int read(char *b, size_t n) { return usb_serial_jtag_read_bytes(b, n, portMAX_DELAY); }
}
