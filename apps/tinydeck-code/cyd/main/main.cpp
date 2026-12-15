// TinyDeck Code, the CYD: the editor's window. The Cardputer sends what to show (rows of code with
// their colours, the tabs, the cursor, pop-ups) and, while a program runs, its drawing commands;
// this side draws it all and sends back touches.
//
// Two boards: the classic CYD (ESP32-2432S028: resistive touch, link on P1) and the CYD-S3 (Hosyond
// ESP32-S3 2.8" IPS, built for the esp32s3 target: capacitive touch FT6336 on I2C, the link on IO43/44
// either way round, the panel set up as TinyDeck Home does, with what Home learned about it in NVS "cyds3").
#include "ili9341.h"
#include "code.h"
#include "view.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_private/periph_ctrl.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdlib.h>
#if CONFIG_IDF_TARGET_ESP32S3
#include "driver/i2c_master.h"
#endif

static const uart_port_t PORT = UART_NUM_0;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }
static const int BAND = 16;

// ---------------------------------------------------------------- TinyDeck Home: the way back
static void tdk_home_feed(uint8_t c)
{
    static const char M[] = "!TDHOME!";
    static uint8_t k = 0;
    if (c == (uint8_t)M[k]) {
        if (++k < 8) return;
        k = 0;
        const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (home && home != esp_ota_get_running_partition()) {
            esp_ota_set_boot_partition(home);
            vTaskDelay(pdMS_TO_TICKS(20));
            esp_restart();
        }
    } else k = c == '!' ? 1 : 0;
}

// Started from one of Home's slots: the next start (power on, a crash) goes to Home, not straight back here
static void tdk_boot_home_next()
{
    const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (home && run && home != run && esp_ota_get_boot_partition() != home) esp_ota_set_boot_partition(home);
}

// ---------------------------------------------------------------- the CYD-S3: what Home learned about it
#if CONFIG_IDF_TARGET_ESP32S3
static uint8_t s3_get(const char *key, uint8_t def)
{
    nvs_handle_t h;
    uint8_t v = def;
    if (nvs_open("cyds3", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, key, &v); nvs_close(h); }
    return v;
}
static void s3_put(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open("cyds3", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, key, v); nvs_commit(h); nvs_close(h); }
}
static bool s_swap, s_swap_saved;   // the link's two pins the other way round (Home keeps the way that worked)
#if CONFIG_IDF_TARGET_ESP32S3
static int s_baud = 5000000;        // the CYD-S3's link speed (cyds3::LINK_BAUD); 2 Mbaud while trying for an older Core 1 half
static int s_tries;
#else
static const int s_baud = CD_BAUD;
#endif
#endif

// ---------------------------------------------------------------- the link
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    if (n > 24) return;
    int len = cd_frame(buf, type, p, n);
    xSemaphoreTake(s_tx, portMAX_DELAY);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
static void link_init()
{
    if (uart_is_driver_installed(PORT)) uart_driver_delete(PORT);
    periph_module_reset(PERIPH_UART0_MODULE);
    periph_module_enable(PERIPH_UART0_MODULE);
    uart_config_t uc = {};
    uc.baud_rate = s_baud;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    uart_driver_install(PORT, 16384, 1024, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
#if CONFIG_IDF_TARGET_ESP32S3
    uart_set_pin(PORT, s_swap ? 44 : 43, s_swap ? 43 : 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);   // TX, RX
    gpio_set_pull_mode((gpio_num_t)(s_swap ? 43 : 44), GPIO_PULLUP_ONLY);
#else
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#endif
    uart_set_baudrate(PORT, s_baud);
}

static VModel M;
static uint32_t s_frames_in, s_heard_at;
// everything waiting: true if the picture changed. Stops at a program's frame (*flip).
static bool poll_link(int wait_ms, bool *flip)
{
    static cd_parser_t ps;
    static uint8_t rx[1024];
    bool changed = false;
    int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(wait_ms));
    while (n > 0) {
        for (int i = 0; i < n; i++) {
            tdk_home_feed(rx[i]);
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!cd_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_frames_in++;
            s_heard_at = ms();
#if CONFIG_IDF_TARGET_ESP32S3
            if (!s_swap_saved) { s_swap_saved = true; if (s3_get("swap", 0) != s_swap) s3_put("swap", s_swap); }   // this way works
#endif
            if (type == CD_BRIGHT && len >= 1) { lcd::backlight(p[0] * 100 / 255); continue; }
            bool f = false;
            if (vm_apply(M, type, p, len, &f)) changed = true;
            if (f) { *flip = true; changed = true; }
        }
        if (*flip) return changed;   // the rest after this frame is shown
        size_t more = 0;
        uart_get_buffered_data_len(PORT, &more);
        if (!more) break;
        n = uart_read_bytes(PORT, rx, more < sizeof rx ? more : sizeof rx, 0);
    }
    return changed;
}

// ---------------------------------------------------------------- touch
#if CONFIG_IDF_TARGET_ESP32S3
// FT6336 (capacitive) on I2C: SDA 16, SCL 15, INT 17, RST 18, at 0x38. Its axes are the panel's portrait
// ones; turned the way LovyanGFX turns them for Home (rotation 3, the touch's offset 2): x = raw y,
// y = 239 - raw x (turned round: x = 319 - raw y, y = raw x).
static i2c_master_dev_handle_t s_ft;
static bool s_flip;
static void touch_begin()
{
    gpio_config_t g = {};
    g.pin_bit_mask = 1ULL << 18;
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    gpio_set_level(GPIO_NUM_18, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(GPIO_NUM_18, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = GPIO_NUM_16;
    bc.scl_io_num = GPIO_NUM_15;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = 0x38;
    dc.scl_speed_hz = 400000;
    i2c_master_bus_add_device(bus, &dc, &s_ft);
}
static bool touch_xy(int *x, int *y)
{
    if (!s_ft) return false;
    uint8_t reg = 0x02, d[5];
    if (i2c_master_transmit_receive(s_ft, &reg, 1, d, 5, 20) != ESP_OK) return false;
    int n = d[0] & 0x0F;
    if (n < 1 || n > 2) return false;
    int rx = (d[1] & 0x0F) << 8 | d[2], ry = (d[3] & 0x0F) << 8 | d[4];
    if (rx > 239) rx = 239;
    if (ry > 319) ry = 319;
    *x = s_flip ? 319 - ry : ry;
    *y = s_flip ? rx : 239 - rx;
    return true;
}
#else
// ---------------------------------------------------------------- touch (XPT2046, TinyDeck Groove's calibration)
static const gpio_num_t T_CLK = GPIO_NUM_25, T_MOSI = GPIO_NUM_32, T_MISO = GPIO_NUM_39, T_CS = GPIO_NUM_33;
static float cal[6];
static bool cal_ok;
static inline void tdelay() { for (volatile int i = 0; i < 12; i = i + 1) {} }
static int xpt(uint8_t c)
{
    gpio_set_level(T_CS, 0);
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(T_MOSI, (c >> i) & 1);
        gpio_set_level(T_CLK, 1); tdelay();
        gpio_set_level(T_CLK, 0); tdelay();
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        gpio_set_level(T_CLK, 1); tdelay();
        v = v << 1 | gpio_get_level(T_MISO);
        gpio_set_level(T_CLK, 0); tdelay();
    }
    gpio_set_level(T_CS, 1);
    if (v & 0x8000) return -1;
    return (v >> 3) & 0xFFF;
}
static bool touch_xy(int *x, int *y)
{
    static uint32_t last;
    static int px, py;
    int z1 = xpt(0xB0), z2 = xpt(0xC0);
    int z = (z1 > 0 && z2 >= 0) ? z1 + 4095 - z2 : 0;
    if (z > 350) {
        xpt(0xD0);
        int rx = xpt(0xD0);
        xpt(0x90);
        int ry = xpt(0x90);
        if (rx > 0 && ry > 0 && rx < 4095 && ry < 4095) { px = rx; py = ry; last = ms(); }
    }
    xpt(0x80);
    if (!last || ms() - last > 50 || !cal_ok) return false;
    int sx = (int)(cal[0] * px + cal[1] * py + cal[2]), sy = (int)(cal[3] * px + cal[4] * py + cal[5]);
    *x = sx < 0 ? 0 : sx > 319 ? 319 : sx;
    *y = sy < 0 ? 0 : sy > 239 ? 239 : sy;
    return true;
}
#endif
static void touch_task(void *)
{
    bool down = false;
    int lx = 0, ly = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(16));
        int x = 0, y = 0;
        bool d = touch_xy(&x, &y);
        if (d) {
            uint8_t m[5] = {(uint8_t)(down ? 2 : 1), (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8)};
            send(CD_TOUCH, m, 5);
            lx = x; ly = y;
        } else if (down) {
            uint8_t m[5] = {0, (uint8_t)lx, (uint8_t)(lx >> 8), (uint8_t)ly, (uint8_t)(ly >> 8)};
            send(CD_TOUCH, m, 5);
        }
        down = d;
    }
}

// ---------------------------------------------------------------- drawing
static uint16_t *bands[3];
static void draw()
{
    uint32_t now = ms();
    lcd::frame_begin();
    for (int y = 0, b = 0; y < CD_H; y += BAND, b = (b + 1) % 3) {
        vm_band(M, bands[b], y, y + BAND, true, now);
        lcd::band(bands[b], BAND);
    }
    lcd::wait();
}

extern "C" void app_main()
{
    tdk_boot_home_next();
    s_tx = xSemaphoreCreateMutex();
#if CONFIG_IDF_TARGET_ESP32S3
    nvs_flash_init();
    s_swap = s3_get("swap", 0);
    s_flip = s3_get("flip", 0);
    lcd::set_flip(s_flip);
    lcd::set_vcom(s3_get("vcom", 0xBD));
    link_init();
    touch_begin();
#else
    link_init();
    if (nvs_flash_init() == ESP_OK) {
        nvs_handle_t h;
        if (nvs_open("groove", NVS_READONLY, &h) == ESP_OK) {
            size_t n = sizeof cal;
            cal_ok = nvs_get_blob(h, "cal", cal, &n) == ESP_OK && n == sizeof cal;
            nvs_close(h);
        }
    }
    gpio_config_t g = {};
    g.pin_bit_mask = (1ULL << T_CLK) | (1ULL << T_MOSI) | (1ULL << T_CS);
    g.mode = GPIO_MODE_OUTPUT;
    gpio_config(&g);
    g.pin_bit_mask = (1ULL << T_MISO) | (1ULL << GPIO_NUM_36);
    g.mode = GPIO_MODE_INPUT;
    gpio_config(&g);
    gpio_set_level(T_CS, 1);
#endif

    lcd::init();
    for (auto &b : bands) b = (uint16_t *)heap_caps_malloc(CD_W * BAND * 2, MALLOC_CAP_DMA);
    uint8_t *canvas = (uint8_t *)heap_caps_malloc(CD_W * CD_H, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!bands[0] || !bands[1] || !bands[2] || !canvas) {
        lcd::fill(0x00F8);
        for (;;) vTaskDelay(1000);
    }
    vm_init(M, canvas);
    xTaskCreatePinnedToCore(touch_task, "touch", 3072, nullptr, 3, nullptr, 0);
    vTaskPrioritySet(nullptr, 5);
    send(CD_HELLO, nullptr, 0);
    draw();
    esp_ota_mark_app_valid_cancel_rollback();

    uint32_t drawn_at = 0, hello_at = ms(), frames_seen = 0, frames_at = ms(), fps_at = ms(), fps = 0;
    bool dirty = true;
    for (;;) {
        bool flip = false;
        if (poll_link(dirty ? 0 : 15, &flip)) dirty = true;
        uint32_t now = ms();
        // nothing heard for 2 s: the link again from scratch, and ask for everything
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2000) {
            frames_at = now;
            xSemaphoreTake(s_tx, portMAX_DELAY);
#if CONFIG_IDF_TARGET_ESP32S3
            if (!s_swap_saved) {   // never heard: maybe the wires are the other way round; after both ways, both at 2 Mbaud
                s_swap = !s_swap;
                s_baud = (++s_tries & 2) ? 2000000 : 5000000;
            }
#endif
            link_init();
            xSemaphoreGive(s_tx);
        }
        if (now - s_heard_at > 1500 && now - hello_at > 1000) { hello_at = now; send(CD_HELLO, nullptr, 0); }
        // a program's frame: at once. The editor: when it changed, and for the cursor's blink.
        bool canvas = M.st.mode == MODE_CANVAS;
        bool blink = !canvas && now - drawn_at > 265;
        if (canvas ? flip : ((dirty && now - drawn_at > 20) || blink)) {
            draw();
            drawn_at = now;
            dirty = false;
            fps++;
        }
        if (now - fps_at > 2000) { uint8_t f = (uint8_t)(fps * 1000 / (now - fps_at)); send(CD_FPS, &f, 1); fps = 0; fps_at = now; }
    }
}
