// GBDuo: a Game Boy / Game Boy Color for the M5Stack Cardputer ADV, with the game on a CYD.
//
//   core 1   the emulator, alone (emu.cpp): one frame, then its sound, paced by the speaker
//   core 0   the panel (scales and sends each frame), the keyboard, the CYD and the companion pages
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "emu.h"
#include "audio.h"
#include "sdcard.h"
#include "settings.h"
#include "cydui.h"
#include "ui.h"
#include "gbcore.h"
#include "home.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "gbduo";

// The keyboard, every 4 ms: the game's buttons go straight to the core, other keys become events.
static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        if (emu::running() && !emu::paused()) {
            uint64_t h = kbd::held();
            emu::set_buttons(ui::game_buttons(h));
            emu::set_fast(ui::fast_held(h));
        }
        vTaskDelay(pdMS_TO_TICKS(4));
    }
}

extern "C" void app_main(void)
{
    esp_ota_mark_app_valid_cancel_rollback();   // a trial boot from Home's bootloader: keep this one
    settings_load();
    home::start();   // as a TinyDeck SD app: the next boot is Home, G0 held 2 s goes there
    hw::init();
    lcd::init();
    lcd::set_mode(g_set.scale);
    lcd::brightness(g_set.lcd_bright);
    ui::init();
    ui::splash("Starting...");
    if (!kbd::init()) ESP_LOGE(TAG, "keyboard not found");
    audio::init(GBCORE_SAMPLE_RATE);
    audio::set_volume(g_set.volume);
    sdcard::mount();
    emu::init();
    cydui::start();
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    ESP_LOGI(TAG, "free RAM %u B, largest block %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    for (;;) {
        std::string rom = ui::browser();
        if (!rom.empty()) ui::play(rom.c_str());
    }
}
