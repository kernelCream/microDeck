// TinyDeck Writer, the Cardputer: a word processor in the manner of LibreOffice Writer. This screen
// has the menus, the Formatting toolbars, the sidebar and the status bar; the CYD shows the page.
// The work is in shared/app.cpp and shared/ui.cpp; here are the board, the link and the tasks.
#include "board.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "gfx.h"
#include "sdcard.h"
#include "app.h"
#include "spell.h"
#include "wr.h"
#include "tdk_return.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <sys/stat.h>

static const char *TAG = "writer";
static const uart_port_t PORT = UART_NUM_1;
extern const uint8_t spell_bin_start[] asm("_binary_spell_bin_start");
extern const uint8_t spell_bin_end[] asm("_binary_spell_bin_end");

// ---------------------------------------------------------------- the link to the CYD
static SemaphoreHandle_t s_tx;
struct Touch { uint8_t state; int16_t x, y; };
static QueueHandle_t s_touch;
static volatile bool s_hello = true, s_need;
static void rx_task(void *)
{
    static wr_parser_t ps;
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(30));
        if (n > 0) {
            size_t more = 0;
            uart_get_buffered_data_len(PORT, &more);
            if (more) n += uart_read_bytes(PORT, rx + 1, more < sizeof rx - 1 ? more : sizeof rx - 1, 0);
        }
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!wr_feed(&ps, rx[i], &type, &p, &len)) continue;
            if (type == W_HELLO) s_hello = true;
            else if (type == W_NEED) s_need = true;
            else if (type == W_TOUCH && len >= 5) {
                Touch t = {p[0], (int16_t)(p[1] | p[2] << 8), (int16_t)(p[3] | p[4] << 8)};
                xQueueSend(s_touch, &t, 0);
            }
        }
    }
}
static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    s_touch = xQueueCreate(32, sizeof(Touch));
    uart_config_t cfg = {};
    cfg.baud_rate = WR_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 16384, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "wrrx", 4096, nullptr, 11, nullptr, 0);
}

namespace plat {
void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[WR_MAXPAY + 8];
    if (n > WR_MAXPAY) return;
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = wr_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
uint32_t ms() { return hw::millis(); }
void brightness(int pct) { lcd::brightness(pct); }
void go_home()
{
    tdk_go_home();
    // flashed on its own: nowhere to go, start again
    esp_restart();
}
int battery() { return hw::battery_pct(); }
bool card() { return sdcard::mounted(); }
bool storage(uint64_t *t, uint64_t *f) { return sdcard::info(t, f); }
const char *root() { return SD_MOUNT; }
size_t free_ram() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }
}

// ---------------------------------------------------------------- the tasks
static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
static void ui_task(void *)
{
    uint32_t drawn = 0;
    for (;;) {
        kbd::Event e;
        // keys first, a few at a time
        for (int k = 0; k < 8 && kbd::next_event(&e, k == 0 ? 10 : 0); k++) app::key(e);
        Touch t;
        while (xQueueReceive(s_touch, &t, 0) == pdTRUE) app::touch(t.state, t.x, t.y);
        if (s_hello) { s_hello = false; app::cyd_hello(); }
        if (s_need) { s_need = false; app::cyd_need(); }
        if (tdk_home_req == 1) { app::before_home(); tdk_home_req = 2; }
        app::tick();
        uint32_t now = hw::millis();
        if (app::screen_dirty() && now - drawn > 25) {
            app::draw();
            gfx::push();
            drawn = now;
        }
    }
}

extern "C" void app_main()
{
    tdk_return_start();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    kbd::init();
    gfx::init();
    gfx::clear(gfx::rgb(0xF2F2F2));
    gfx::rect(0, 0, gfx::W, 30, gfx::rgb(0x2A6FCE));
    gfx::text(10, 21, "microDeck Writer", gfx::rgb(0xFFFFFF), gfx::M);
    gfx::text(10, 60, "Opening the SD card...", gfx::rgb(0x6E6E6E), gfx::S);
    gfx::push();
    lcd::brightness(80);
    link_start();
    sdcard::mount();
    if (sdcard::mounted()) mkdir(SD_MOUNT "/Documents", 0775);
    spell::init(spell_bin_start, (size_t)(spell_bin_end - spell_bin_start));
    app::init();
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "Writer: %u KB free", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    xTaskCreatePinnedToCore(input_task, "input", 3072, nullptr, 9, nullptr, 1);
    xTaskCreatePinnedToCore(ui_task, "ui", 20480, nullptr, 7, nullptr, 1);
}
