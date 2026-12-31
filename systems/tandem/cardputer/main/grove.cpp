// The Grove port's GPS: whichever of its two pins and the usual speeds the sentences come in on. It only receives.
#include "hw.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <string.h>

namespace grove {
constexpr uart_port_t PORT = UART_NUM_2;
static const int PINS[2] = {PIN_GROVE_1, PIN_GROVE_2}, BAUDS[] = {9600, 115200, 38400, 57600, 19200, 4800};
constexpr int TRIES = 12;
static std::function<void(int, int, bool, const uint8_t *, size_t)> s_out;
static std::atomic<bool> s_want{false};
static TaskHandle_t s_task;

// whole sentences whose sums are right
struct Line {
    char b[96];
    int n = 0;
    bool in = false;
    bool feed(char c)
    {
        if (c == '$') { in = true, n = 0; return false; }
        if (!in) return false;
        if (c == '\r' || c == '\n') {
            in = false;
            if (n < 6 || b[n - 3] != '*') return false;
            uint8_t s = 0;
            for (int i = 0; i < n - 3; i++) s ^= (uint8_t)b[i];
            auto h = [](char x) { return x >= '0' && x <= '9' ? x - '0' : (x | 32) >= 'a' && (x | 32) <= 'f' ? (x | 32) - 'a' + 10 : 99; };
            return h(b[n - 2]) * 16 + h(b[n - 1]) == s;
        }
        if (n < (int)sizeof b) b[n++] = c; else in = false;
        return false;
    }
};

static void run(void *)
{
    uint8_t b[256];
    int at = 0;        // the pin and speed that worked last stays the first one tried
    for (;;) {
        while (!s_want) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uart_config_t c = {};
        c.baud_rate = 9600, c.data_bits = UART_DATA_8_BITS, c.stop_bits = UART_STOP_BITS_1, c.source_clk = UART_SCLK_DEFAULT;
        uart_driver_install(PORT, 2048, 0, 0, nullptr, 0);
        uart_param_config(PORT, &c);
        while (s_want) {
            const int pin = PINS[at % 2], baud = BAUDS[at / 2];
            uart_set_baudrate(PORT, (uint32_t)baud);
            uart_set_pin(PORT, UART_PIN_NO_CHANGE, pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
            gpio_set_pull_mode((gpio_num_t)pin, GPIO_PULLUP_ONLY);   // a loose wire reads idle, not noise
            uart_flush_input(PORT);
            s_out(pin, baud, false, nullptr, 0);
            Line l;
            int good = 0;
            uint32_t t0 = hw::millis(), ok = 0;
            while (s_want) {
                const int n = uart_read_bytes(PORT, b, sizeof b, pdMS_TO_TICKS(40));
                const uint32_t now = hw::millis();
                for (int i = 0; i < n; i++) if (l.feed((char)b[i])) good++, ok = now;
                if (good >= 2) { if (n > 0) s_out(pin, baud, true, b, (size_t)n); if (now - ok > 4000) break; }   // it went quiet: look again
                else if (now - t0 > 1600) { at = (at + 1) % TRIES; break; }   // they send once a second
            }
        }
        uart_driver_delete(PORT);
    }
}
void init(std::function<void(int, int, bool, const uint8_t *, size_t)> out) { s_out = std::move(out); xTaskCreate(run, "gps", 3584, nullptr, 5, &s_task); }
void gps(bool on) { if (on != s_want) { s_want = on; if (on) xTaskNotifyGive(s_task); } }
}
