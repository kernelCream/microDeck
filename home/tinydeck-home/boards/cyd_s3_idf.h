// The CYD-S3 for the ESP-IDF apps (Sky, Suncoast, Academy): what cyd_s3_board.h is for the Arduino ones.
// cyd_s3_idf.cpp takes the place of an app's ili9341.cpp when it is built for the CYD-S3, under the same
// lcd:: names (init, frame_begin / rows_begin, band, wait, fill, backlight, write_hz):
//   the panel     ILI9341V on an IPS glass with its maker's values and this panel's VCOM, as Home sets it up
//                 (NVS "cyds3": vcom, flip), colours inverted, turned 180 when Home holds the board that way
//   frames        the bands an app sends are gathered into a frame (PSRAM); the frame goes to the panel in
//                 its own row order, turned, started where the refresh can't meet it, from a task of its own
//                 while the app draws the next (no seam when the picture moves). Two frames, kept whole.
// and here, for the app's main.cpp:
//   touch         the FT6336G (I2C 0x38, SDA 16, SCL 15): up to two fingers, in screen coordinates
//   the link      UART0 on the UART connector (IO43 / IO44, either way round as Home found it), 5 Mbaud
#pragma once
#include <stdint.h>
#include "driver/uart.h"

namespace cyds3 {
constexpr int LINK_BAUD = 5000000;
void link_pins(uart_port_t port);        // the pins, the way round that worked last time (Home's "swap")
void link_heard();                       // a whole frame came in: this way round works (kept)
void link_try_other(uart_port_t port);   // nothing heard for 1.5 s: the other way round (then both at 2 Mbaud)
int link_baud();                         // the baud to (re)start the link at: LINK_BAUD, or 2 Mbaud while trying it
bool touch_begin();
int touch_read(int x[2], int y[2]);      // fingers down (0..2), screen coordinates
}
