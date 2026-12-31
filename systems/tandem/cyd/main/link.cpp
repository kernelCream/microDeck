// The wire to Core 1: UART0 on the board's UART connector, whichever way round its two wires are (as Home found, or by
// trying).
#include "board.h"
#include "bus.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace wire {
#ifdef TANDEM_QEMU
constexpr uart_port_t PORT = UART_NUM_1;   // (0 is the emulator's console)
#else
constexpr uart_port_t PORT = UART_NUM_0;
#endif
static bool s_swapped, s_sure;
static void pins() { uart_set_pin(PORT, s_swapped ? 44 : 43, s_swapped ? 43 : 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE); gpio_set_pull_mode((gpio_num_t)(s_swapped ? 43 : 44), GPIO_PULLUP_ONLY); }

struct Uart : c1::Port {
    void write(const uint8_t *p, size_t n) override { uart_write_bytes(PORT, p, n); }
    int read(uint8_t *p, size_t n, int ms) override
    {
        if (!s_sure) look();
        int k = uart_read_bytes(PORT, p, 1, pdMS_TO_TICKS(ms));
        if (k <= 0) return 0;
        size_t more = 0;
        uart_get_buffered_data_len(PORT, &more);
        if (more > n - 1) more = n - 1;
        if (more) k += uart_read_bytes(PORT, p + 1, more, 0);
        return k;
    }
    void look()
    {
        static int64_t since = esp_timer_get_time();
        if (c1::status().online) { s_sure = true; if (dev::nvs_u8("swap", 2) != s_swapped) dev::set_nvs_u8("swap", s_swapped); return; }
        if (esp_timer_get_time() - since < 1500000) return;
        since = esp_timer_get_time();
        s_swapped = !s_swapped;
        pins();
    }
};

static void install(void *who)
{
    uart_config_t c = {};
    c.baud_rate = bus::BAUD, c.data_bits = UART_DATA_8_BITS, c.stop_bits = UART_STOP_BITS_1, c.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 24 * 1024, 8 * 1024, 0, nullptr, 0);
    uart_param_config(PORT, &c);
    s_swapped = dev::nvs_u8("swap", 0) == 1;
    pins();
    uart_set_rx_full_threshold(PORT, 64);   // of 128 bytes: 128 us to spare at this speed
    uart_set_rx_timeout(PORT, 2);
    xTaskNotifyGive((TaskHandle_t)who);
    vTaskDelete(nullptr);
}
c1::Port *open()
{
    // its interrupt belongs to the processor that asks for it: not the radio's
    xTaskCreatePinnedToCore(install, "open", 3072, xTaskGetCurrentTaskHandle(), 10, nullptr, 1);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    static Uart u;
    return &u;
}

// Before a restart: what's being said is finished, and nothing interrupts any more. (The emulator keeps an interrupt that
// was pending through its reset, and then never gets past it.)
void quiet()
{
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(100));
    uart_disable_intr_mask(PORT, UINT32_MAX);
}

// Switched off, as far as this board can be: its wires can't wake it from deep sleep, so it sleeps lightly until Core 1
// (woken by its G0 key) talks again.
void sleep_until_heard()
{
    uart_wait_tx_done(PORT, pdMS_TO_TICKS(100));
    for (;;) {
        uart_flush_input(PORT);
        const gpio_num_t rx = (gpio_num_t)(s_swapped ? 43 : 44);
        gpio_wakeup_enable(rx, GPIO_INTR_LOW_LEVEL);   // a quiet wire is high
        esp_sleep_enable_gpio_wakeup();
        esp_light_sleep_start();
        gpio_wakeup_disable(rx);
        size_t n = 0;
        for (int i = 0; i < 30 && n < 16; i++) { vTaskDelay(pdMS_TO_TICKS(20)); uart_get_buffered_data_len(PORT, &n); }
        if (n >= 16) return;   // more than a spark
    }
}
}
