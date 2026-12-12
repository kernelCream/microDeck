// MicroKnowledge, the Cardputer: the computer of the offline library. Keys, the SD card and every page
// live here; the CYD above is told what to show over the link. The work is in shared/kn_*.cpp (the PC
// simulation runs the same code); here are the board, the link and the tasks.
// G0 held 2 s: TinyDeck Home.
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "board.h"
#include "sdcard.h"
#include "tdk_return.h"
#include "kn.h"
#include "kn_link.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>

static const char *TAG = "knowledge";
static const uart_port_t PORT = UART_NUM_1;
static const int BRIGHT = 70, DIMMED = 6;

// ---------------------------------------------------------------- time: TinyDeck Home's zone
static int s_tz;
static int tz_minutes()
{
    nvs_handle_t h;
    int tz = 0;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return 0;
    uint8_t b[20];
    size_t n = sizeof b;
    if (nvs_get_blob(h, "prefs", b, &n) == ESP_OK && n == 20) tz = (int16_t)(b[12] | b[13] << 8) + (b[14] ? 60 : 0);
    nvs_close(h);
    return tz;
}

// ---------------------------------------------------------------- the link
static SemaphoreHandle_t s_tx, s_mux;
struct Frame { uint8_t type; uint16_t len; uint8_t p[KL_MAX]; };
static QueueHandle_t s_frames;
static volatile bool s_touched;

static void rx_task(void *)
{
    static kl_parser_t ps;
    static Frame f;
    uint8_t rx[128];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!kl_feed(&ps, rx[i], &type, &p, &len)) continue;
            if (type == KL_TOUCH) { s_touched = true; continue; }
            f.type = type;
            f.len = (uint16_t)len;
            memcpy(f.p, p, len);
            xQueueSend(s_frames, &f, 0);
        }
    }
}

static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    s_frames = xQueueCreate(8, sizeof(Frame));
    uart_config_t c = {};
    c.baud_rate = KL_BAUD;
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 2048, 16384, 0, nullptr, 0);
    uart_param_config(PORT, &c);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "klrx", 4096, nullptr, 11, nullptr, 0);
}

// ---------------------------------------------------------------- what the app asks of the board
static int s_battery = -1;
static bool s_charging;
namespace plat {
void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[KL_MAX + 8];
    if (n > KL_MAX) return;
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = kl_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
uint32_t ms() { return hw::millis(); }
uint32_t now()
{
    time_t t = time(nullptr);
    return t > 1700000000 ? (uint32_t)(t + s_tz * 60) : 0;
}
int battery() { return s_battery; }
bool charging() { return s_charging; }
const char *root() { return "/sd"; }
}

static void before_home()
{
    xSemaphoreTake(s_mux, pdMS_TO_TICKS(2000));
    kn::before_home();
}

// ---------------------------------------------------------------- the loop
static Screen s_screen(LCD_W, LCD_H, 27);

static void input_task(void *)
{
    for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); }
}

static void main_task(void *)
{
    uint32_t last_batt = 0, frame = 0, last_key = hw::millis();
    bool dim = false;
    static Frame f;
    for (;;) {
        uint32_t t = hw::millis();
        xSemaphoreTake(s_mux, portMAX_DELAY);
        kbd::Event e;
        bool woke = false;
        while (kbd::next_event(&e, 0)) {
            woke = true;
            if (dim) continue;   // the first key only wakes the screen
            kn::key(e);
        }
        if (s_touched) { s_touched = false; woke = true; }
        if (woke) {
            last_key = t;
            if (dim) { dim = false; lcd::brightness(BRIGHT); }
        }
        while (xQueueReceive(s_frames, &f, 0)) kn::frame(f.type, f.p, f.len);
        if (t - last_batt > 5000 || !last_batt) {
            last_batt = t | 1;
            s_battery = hw::battery_pct();
            s_charging = hw::battery_volts() > 4.22f;
        }
        if (!dim && t - last_key > 90000) { dim = true; lcd::brightness(DIMMED); }
        kn::tick();
        if (kn::dirty()) s_screen.render([](Gfx &g) { kn::draw(g); }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        xSemaphoreGive(s_mux);
        if (++frame == 10) esp_ota_mark_app_valid_cancel_rollback();
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

extern "C" void app_main()
{
    tdk_return_start();
    tdk_before_home = before_home;
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    s_tz = tz_minutes();
    s_mux = xSemaphoreCreateMutex();
    srand(esp_random());
    hw::init();
    lcd::init();
    lcd::brightness(BRIGHT);
    kbd::init();
    link_start();
    s_screen.begin(&lcd::dev(), true);
    sdcard::mount();
    kn::init();
    ESP_LOGI(TAG, "MicroKnowledge: free RAM %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 12, nullptr, 0);
    xTaskCreatePinnedToCore(main_task, "knowledge", 24576, nullptr, 8, nullptr, 1);
}
