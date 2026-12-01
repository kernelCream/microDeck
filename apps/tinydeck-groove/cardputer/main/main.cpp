// TinyDeck Groove: a pocket groovebox for the Cardputer ADV + CYD.
//
//   Cardputer core 1   the sound: synths, drums, effects and the sequencer clock (engine.cpp)
//   Cardputer core 0   keyboard, its screen (scope, knobs), the link to the CYD, the song
//   CYD                the touch surface: beat grid, piano roll, XY effects pad, mixer (../cyd)
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "sdcard.h"
#include "song.h"
#include "engine.h"
#include "wire.h"
#include "tdk_return.h"
#include "ui.h"
#include "quest.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(4));
    }
}

extern "C" void app_main(void)
{
    // Flash storage for progress: it must be initialised before anything reads or writes it.
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    hw::init();
    lcd::init();
    lcd::brightness(75);
    kbd::init();
    audio::init(SAMPLE_RATE);
    audio::set_volume(10);   // unity: the engine has its own master volume
    sdcard::mount();
    song::init();
    quest::init();
    engine::start();
    wire::start();
    tdk_return_start();   // hold G0 for 2 s: back to TinyDeck Home
    xTaskCreatePinnedToCore(input_task, "input", 3072, nullptr, 15, nullptr, 0);
    ESP_LOGI("groove", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ui::run();
}
