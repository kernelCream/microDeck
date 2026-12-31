// Tandem's Core 1: everything Core 2 needs that is on this side of the deck, behind one small protocol (shared/bus.h).
// It decides nothing. Three tasks: "link" reads the wire and does what's asked, "io" looks at the keys and sensors, and
// the sound has its own (sound.cpp).
#include "hw.h"
#include "io_service.h"
#include "service.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "soc/rtc_cntl_reg.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <atomic>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

constexpr uart_port_t LINK = UART_NUM_1;
static std::atomic<int> s_sense{0}, s_power{0}, s_cpu{0};
static std::atomic<uint32_t> s_power_at{0};
static IoService *s_io;

struct Core1 : Board {
    uint32_t ms() override { return hw::millis(); }
    void send(const uint8_t *p, size_t n) override { uart_write_bytes(LINK, p, n); }
    void draw(const uint8_t *p, size_t n, bool *good) override { *good = lcd::draw(p, n); }
    void light(int pct) override { lcd::light(pct); }
    void panel_rate(int refresh, int hz) override { lcd::rate(refresh, hz); }
    void volume(int pct) override { sound::volume(pct); }
    void tone(int hz, int ms) override { sound::tone(hz, ms); }
    int pcm_open(int rate) override { return sound::pcm_open(rate); }
    void pcm(const int16_t *s, size_t n) override { sound::pcm(s, n); }
    uint32_t pcm_played() override { return sound::pcm_played(); }
    uint32_t pcm_room() override { return sound::pcm_room(); }
    void pcm_close(bool) override { sound::pcm_close(); }
    void sense(int what) override { s_sense = what; grove::gps(what & bus::S_GPS); }
    int monitor(bool on, int ch, int snap) override { return radio::monitor(on, ch, snap); }
    void status(bus::Status *s) override
    {
        const int pct = hw::battery_pct();
        s->batt_pct = (uint8_t)(pct < 0 ? 255 : pct), s->batt_mv = (uint16_t)(hw::battery_volts() * 1000);
        s->flags = (uint8_t)((hw::usb() ? bus::F_CHARGING : 0) | (radio::on() ? bus::F_MON : 0));
        s->cpu = (uint8_t)s_cpu.load();
        s->free_ram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), s->up_s = hw::millis() / 1000;
        uint32_t seen, lost;
        int ch;
        radio::stat(&seen, &lost, &ch);
        s->mon_seen = seen, s->mon_drop = lost, s->mon_ch = (uint8_t)ch, s->sense = (uint8_t)s_sense.load();
        strlcpy(s->fw, esp_app_get_description()->version, sizeof s->fw);
    }
    int mount() override { return sd::mount(); }
    int umount() override { return sd::umount(); }
    const char *card() override { return sd::mounted() ? "/sd" : nullptr; }
    int statfs(uint64_t *t, uint64_t *f) override { return sd::info(t, f); }
    int groove(bool on) override { return sound::groove(on, [](uint8_t t, const void *p, size_t n) { s_io->send(bus::T_GROOVE, &t, 1, p, n); }); }
    void groove_in(uint8_t t, const uint8_t *p, size_t n) override { ::groove::message(t, p, n); }
    std::vector<uint8_t> i2c() override { return hw::i2c_scan(); }
    void power(bool off) override { s_power_at = hw::millis(), s_power = off ? 1 : 2; }
    void clock(uint32_t t, const char *tz) override
    {
        setenv("TZ", *tz ? tz : "UTC0", 1);
        tzset();
        const struct timeval v = {(time_t)t, 0};
        settimeofday(&v, nullptr);
    }
};
static Core1 s_board;

static void power_off();
static void link_task(void *)
{
    static uint8_t b[2048];
    uint32_t looked = hw::millis(), bad = 0;
    for (;;) {
        int n = uart_read_bytes(LINK, b, 1, pdMS_TO_TICKS(15));
        if (n > 0) {
            size_t more = 0;
            uart_get_buffered_data_len(LINK, &more);
            if (more) n += uart_read_bytes(LINK, b + 1, more < sizeof b - 1 ? more : sizeof b - 1, 0);
            s_io->feed(b, (size_t)n);
            continue;
        }
        s_io->idle();
        if (s_power && hw::millis() - s_power_at > 200) { if (s_power == 1) power_off(); else esp_restart(); }
        // The card has no switch that says it's there. Only this task touches it, so it's asked here, when nothing comes in.
        if (hw::millis() - looked > (sd::mounted() ? 2000u : 5000u)) {
            looked = hw::millis();
            if (!sd::mounted()) sd::mount();
            else if (sd::still_there()) bad = 0;
            else if (++bad >= 2) { bad = 0; s_io->card_gone(); sd::umount(); }
        }
    }
}

static void power_off()
{
    lcd::off();
    s_io->card_gone();
    sd::umount();
    radio::monitor(false, 0, 0);
    hw::sleep_parts();
    while (hw::g0()) vTaskDelay(20);   // it's also what wakes it up again
    vTaskDelay(pdMS_TO_TICKS(50));
    uart_wait_tx_done(LINK, pdMS_TO_TICKS(100));
    // the wire to Core 2 stays high and the light dark: Core 2 sleeps too, and a loose wire would wake it
    gpio_set_direction((gpio_num_t)PIN_LINK_TX, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)PIN_LINK_TX, 1);
    rtc_gpio_hold_en((gpio_num_t)PIN_LINK_TX);
    gpio_set_direction((gpio_num_t)PIN_LCD_BL, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)PIN_LCD_BL, 0);
    gpio_hold_en((gpio_num_t)PIN_LCD_BL);
    gpio_deep_sleep_hold_en();
    rtc_gpio_pullup_en((gpio_num_t)PIN_G0), rtc_gpio_pulldown_dis((gpio_num_t)PIN_G0);
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_G0, 0);
    esp_deep_sleep_start();
}

static bool s_trial;   // run from microDeck Home's slot
static char s_why[160];  // how this start came about, for Core 2's dmesg
static void io_task(void *)
{
    TickType_t next = xTaskGetTickCount();
    bool alone = false, told = false;
    uint32_t cpu_at = 0, panel_at = 0, alone_at = hw::millis();
    uint64_t idle = 0;
    for (uint32_t i = 0;; i++) {
        vTaskDelayUntil(&next, pdMS_TO_TICKS(5));
        if (xTaskGetTickCount() - next > 50) next = xTaskGetTickCount();
        hw::keys([](uint64_t held) { s_io->keys(held); });
        s_io->poll();
        sound::groove_tick();
        radio::tick();
        lcd::follow();
        const uint32_t now = hw::millis();
        if (i % 4 == 0 && (s_sense & bus::S_IMU)) {
            int16_t v[6];
            if (hw::imu_read(v, v + 3)) s_io->send(bus::T_IMU, &now, 4, v, 12);
        }
        if (now - cpu_at >= 1000) {
            const uint64_t t = ulTaskGetIdleRunTimeCounterForCore(0) + ulTaskGetIdleRunTimeCounterForCore(1);
            const uint32_t us = (now - cpu_at) * 2000;
            const int busy = 100 - (int)((t - idle) * 100 / (us ? us : 1));
            s_cpu = busy < 0 ? 0 : busy > 100 ? 100 : busy;
            idle = t, cpu_at = now;
        }
        if (now - panel_at >= 1000) {
            panel_at = now;
            char t[80];
            if (lcd::tend(t, sizeof t)) {
                ESP_LOGW("core1", "%s", t);
                s_io->send(bus::T_REDRAW, nullptr, 0), s_io->send(bus::T_LOG, t, strlen(t));
            }
        }
        if (s_io->online() && !told) told = true, s_io->send(bus::T_LOG, s_why, strlen(s_why));
        if (!s_io->online()) told = false;   // Core 2 may have restarted, and forgotten
        if (s_io->online()) alone = false, alone_at = now;
        else if (!alone && now - alone_at > 4000) { alone = true; lcd::message("microDeck", "Waiting for Core 2"); lcd::light(40); }
        else if (s_trial && now - alone_at > 12000) esp_restart();   // Core 2 is back in Home: follow it
    }
}

static void link_open(void *who)
{
    uart_config_t c = {};
    c.baud_rate = bus::BAUD, c.data_bits = UART_DATA_8_BITS, c.stop_bits = UART_STOP_BITS_1, c.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(LINK, 24 * 1024, 4 * 1024, 0, nullptr, 0));
    uart_param_config(LINK, &c);
    uart_set_pin(LINK, PIN_LINK_TX, PIN_LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_LINK_RX, GPIO_PULLUP_ONLY);
    uart_set_rx_full_threshold(LINK, 64);   // of 128 bytes: 128 us to spare at this speed
    uart_set_rx_timeout(LINK, 2);
    xTaskNotifyGive((TaskHandle_t)who);
    vTaskDelete(nullptr);
}

extern "C" void app_main()
{
    // Switched off, Core 1 sleeps with its pins held, and waking up doesn't let go of them: not just the light's, all of the
    // digital ones. (gpio_deep_sleep_hold_dis() is only about the next sleep.)
    const uint32_t iso = REG_READ(RTC_CNTL_DIG_ISO_REG), held = REG_READ(RTC_CNTL_DIG_PAD_HOLD_REG);
    const esp_reset_reason_t why = esp_reset_reason();
    snprintf(s_why, sizeof s_why, "started after %s; pins were %s (%08x %08x)", why == ESP_RST_DEEPSLEEP ? "being off" : why == ESP_RST_POWERON ? "power came on" : why == ESP_RST_SW ? "a restart" : why == ESP_RST_BROWNOUT ? "the power dipped" : why == ESP_RST_PANIC ? "a crash" : "a reset",
             iso & RTC_CNTL_DG_PAD_AUTOHOLD || held ? "held" : "free", (unsigned)iso, (unsigned)held);
    gpio_deep_sleep_hold_dis();
    gpio_force_unhold_all();
    gpio_hold_dis((gpio_num_t)PIN_LCD_BL);
    rtc_gpio_hold_dis((gpio_num_t)PIN_LINK_TX);
    rtc_gpio_deinit((gpio_num_t)PIN_LINK_TX), rtc_gpio_deinit((gpio_num_t)PIN_G0);
    nvs_flash_init();
    // run as an SD app of microDeck Home, the next start is Home's again
    const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    s_trial = home && home != esp_ota_get_running_partition();
    if (s_trial) esp_ota_set_boot_partition(home);
    else esp_ota_mark_app_valid_cancel_rollback();

    lcd::init();   // first: whatever else goes wrong, there's something to see
    hw::init();
    {
        const size_t n = strlen(s_why);
        strlcat(s_why, "; ", sizeof s_why), lcd::report(s_why + n + 2, sizeof s_why - n - 2);
    }
    sound::init();
    hw::imu_init();
    sd::mount();

    // its interrupt belongs to the processor that asks for it: not the radio's
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    xTaskCreatePinnedToCore(link_open, "open", 3072, me, 10, nullptr, 1);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    s_io = new IoService(&s_board);
    grove::init([](int pin, int baud, bool locked, const uint8_t *p, size_t n) {
        const uint8_t h[6] = {(uint8_t)pin, (uint8_t)baud, (uint8_t)(baud >> 8), (uint8_t)(baud >> 16), 0, locked};
        s_io->send(bus::T_GPS, h, 6, p, n);
    });
    radio::init([](const radio::Frame &f, const uint8_t *p) {
        const uint8_t h[9] = {(uint8_t)f.us, (uint8_t)(f.us >> 8), (uint8_t)(f.us >> 16), (uint8_t)(f.us >> 24), (uint8_t)f.rssi, f.channel, f.rate, (uint8_t)f.len, (uint8_t)(f.len >> 8)};
        s_io->send(bus::T_AIR, h, 9, p, f.cap);
    });
    xTaskCreatePinnedToCore(link_task, "link", 6144, nullptr, 10, nullptr, 0);
    xTaskCreatePinnedToCore(io_task, "io", 5120, nullptr, 9, nullptr, 1);
    ESP_LOGI("core1", "%s", s_why);
    ESP_LOGI("core1", "up; %u KB free", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024));
}
