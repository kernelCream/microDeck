// TinyDeck Academy, the Cardputer: free courses offline. This screen finds them (subjects, search,
// your courses); the CYD shows the lesson. The work is in shared/academy.cpp and shared/adata.cpp;
// here are the board, the link and the tasks.
#include "board.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "gfx.h"
#include "sdcard.h"
#include "academy.h"
#include "esp_random.h"
#include "wr.h"
#include "tdk_return.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <sys/stat.h>
#include <string.h>

static const char *TAG = "academy";
static const uart_port_t PORT = UART_NUM_1;

// ---------------------------------------------------------------- the link to the CYD
static SemaphoreHandle_t s_tx;
struct Touch { uint8_t state; int16_t x, y; };
static QueueHandle_t s_touch;
static volatile bool s_hello = true, s_need;
// pictures the CYD asked for (the receiving task fills it, the UI task empties it)
static uint32_t s_pics[16];
static volatile int s_pics_n;
static portMUX_TYPE s_pics_mux = portMUX_INITIALIZER_UNLOCKED;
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
            else if (type == W_IMG_NEED) {
                portENTER_CRITICAL(&s_pics_mux);
                for (int k = 0; k + 4 <= len && s_pics_n < 16; k += 4) memcpy(&s_pics[s_pics_n++], p + k, 4);
                portEXIT_CRITICAL(&s_pics_mux);
            }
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
    uint8_t kind = 0;   // the CYD TinyDeck Home saw up there: a CYD-S3 (2) takes the link at 5 Mbaud
    nvs_handle_t h;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &kind); nvs_close(h); }
    cfg.baud_rate = kind == 2 ? WR_BAUD_S3 : WR_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0);   // (a small send buffer: the RAM is the articles')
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
uint32_t random32() { return esp_random(); }
void brightness(int pct) { lcd::brightness(pct); }
void go_home()
{
    tdk_go_home();
    // flashed on its own: nowhere to go, start again
    esp_restart();
}
const char *root() { return SD_MOUNT; }
size_t free_ram() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }
void present()
{
    // a long piece of work shows how far it is, and the watchdog sees the task alive
    academy::draw();
    gfx::push();
    vTaskDelay(1);
}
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
        for (int k = 0; k < 8 && kbd::next_event(&e, k == 0 ? 10 : 0); k++) academy::key(e);
        Touch t;
        while (xQueueReceive(s_touch, &t, 0) == pdTRUE) academy::touch(t.state, t.x, t.y);
        if (s_hello) { s_hello = false; academy::cyd_hello(); }
        if (s_need) { s_need = false; academy::cyd_need(); }
        if (s_pics_n) {
            uint32_t ids[16];
            portENTER_CRITICAL(&s_pics_mux);
            int n = s_pics_n;
            memcpy(ids, s_pics, n * 4);
            s_pics_n = 0;
            portEXIT_CRITICAL(&s_pics_mux);
            academy::cyd_pictures(ids, n);
        }
        if (tdk_home_req == 1) { academy::before_home(); tdk_home_req = 2; }
        academy::tick();
        uint32_t now = hw::millis();
        if (academy::screen_dirty() && now - drawn > 25) {
            academy::draw();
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
    gfx::clear(gfx::rgb(0xFFFFFF));
    gfx::text(88, 60, "Academy", gfx::rgb(0x24292E), gfx::R);
    gfx::text(89, 60, "Academy", gfx::rgb(0x24292E), gfx::R);
    gfx::text(70, 78, "opening the SD card...", gfx::rgb(0x72777D), gfx::T);
    gfx::push();
    lcd::brightness(80);
    link_start();
    sdcard::mount();
    academy::init();
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "Academy: %u KB free", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    xTaskCreatePinnedToCore(input_task, "input", 3072, nullptr, 9, nullptr, 1);
    xTaskCreatePinnedToCore(ui_task, "ui", 28672, nullptr, 7, nullptr, 1);
}
