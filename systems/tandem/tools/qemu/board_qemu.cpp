// Core 2 in Espressif's emulator: it has no panel, touch or USB. The picture stays in memory, and the serial console
// (UART0) stands in for the other two: Ctrl-] sends the picture as hex, Ctrl-\ "down x y" Enter is a finger.
#include "board.h"
#include "wm.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static Color *s_back, *s_shown;
static uint32_t s_flips;
namespace disp {
Color *back() { return s_back; }
void flip(int y0, int y1) { memcpy(s_shown + y0 * 320, s_back + y0 * 320, (size_t)(y1 - y0) * 640); s_flips++; }
void show(const Color *px, int y0, int y1, const Color *) { memcpy(s_shown + y0 * 320, px + y0 * 320, (size_t)(y1 - y0) * 640); s_flips++; }
void let_go(const Color *) {}
void light(int, int low) { c1::light(low); }
void lower(const Color *px) { c1::blit_frame(px); }
int vcom() { return 61; }
void vcom(int) {}
std::string about() { return "in the emulator"; }
}
namespace panel {
void init() { s_back = (Color *)heap_caps_calloc(320 * 240, 2, MALLOC_CAP_SPIRAM), s_shown = (Color *)heap_caps_calloc(320 * 240, 2, MALLOC_CAP_SPIRAM); }
void off() {}
}
namespace touch { void start() {} }
namespace usb {
void open() { uart_driver_install(UART_NUM_0, 1024, 4096, 0, nullptr, 0); }
void write(const char *s, size_t n) { if (uart_is_driver_installed(UART_NUM_0)) uart_write_bytes(UART_NUM_0, s, n); else fwrite(s, 1, n, stdout); }
static void picture()
{
    char l[320 * 4 + 2];
    char t[40];
    write(t, (size_t)snprintf(t, sizeof t, "\n@@PICTURE %u\n", (unsigned)s_flips));
    for (int y = 0; y < 240; y++) {
        for (int x = 0; x < 320; x++) snprintf(l + x * 4, 5, "%04x", s_shown[y * 320 + x]);
        l[1280] = '\n';
        write(l, 1281);
    }
}
int read(char *b, size_t n)
{
    static char f[24];
    static int fn = -1;
    for (;;) {
        char c;
        if (uart_read_bytes(UART_NUM_0, &c, 1, portMAX_DELAY) != 1) continue;
        if (fn >= 0) {
            if (c != '\n' && fn < 23) { f[fn++] = c; continue; }
            f[fn] = 0, fn = -1;
            int d = 0, x = 0, y = 0;
            if (sscanf(f, "%d %d %d", &d, &x, &y) == 3) wm::input_touch(d, x, y);
        } else if (c == 0x1C) fn = 0;
        else if (c == 0x1D) picture();
        else { b[0] = c; return 1; }
    }
}
}
