// dark116 OS for the M5Stack Cardputer ADV (+ CYD terminal screen on P1).
//
//   boot: NVS, hardware, the root filesystem (LittleFS on the internal flash) and the SD card,
//   the kernel (process table, pid 1), the console (keyboard, screens, USB serial), then init: the
//   login prompt on tty1. Every command is a process running on its own FreeRTOS task.
#include "tdk_return.h"
#include "board.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "sdcard.h"
#include "console.h"
#include "os.h"
#include "port.h"
#include "init.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string>
#include <stdlib.h>

namespace port { bool mount_root(); }

// kernel messages (ESP_LOG) go to the dmesg ring buffer instead of the console
static int log_to_dmesg(const char *fmt, va_list ap)
{
    char b[200];
    int n = vsnprintf(b, sizeof b, fmt, ap);
    // strip the colour codes and the trailing newline
    std::string s;
    for (int i = 0; i < n && b[i]; i++) {
        if (b[i] == 27) { while (i < n && b[i] != 'm') i++; continue; }
        if (b[i] == '\n' || b[i] == '\r') continue;
        s += b[i];
    }
    if (!s.empty()) os::dmesg_log(s.c_str());
    return n;
}

static void init_main(void *)
{
    // pid 1 lives on this task
    os::kernel_init();
    console::start();
    tdk_return_start();   // hold G0 for 2 s: back to TinyDeck Home
    os::dmesg_log(("dark116 version " + std::string(os::KERNEL_RELEASE) + " " + os::KERNEL_VERSION).c_str());
    os::dmesg_log(("Machine model: " + port::board()).c_str());
    os::dmesg_log(("Reset reason: " + port::reset_reason()).c_str());
    init::boot("", nullptr);
    vTaskDelete(nullptr);
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    esp_log_set_vprintf(log_to_dmesg);
    hw::init();
    lcd::init();
    lcd::brightness(atoi(port::setting("bright", "70").c_str()));
    port::set_backlight(atoi(port::setting("bright", "70").c_str()));
    {
        auto &d = lcd::dev();
        d.setTextColor(0x07E0, 0);
        d.setTextDatum(lgfx::middle_center);
        d.setFont(&lgfx::fonts::Font2);
        d.drawString("dark116 OS", LCD_W / 2, LCD_H / 2 - 8);
        d.setFont(&lgfx::fonts::Font0);
        d.setTextColor(0x8410, 0);
        d.drawString("mounting the root filesystem...", LCD_W / 2, LCD_H / 2 + 12);
    }
    kbd::init();
    if (!port::mount_root()) ESP_LOGE("dark116", "root filesystem failed to mount");
    sdcard::mount();
    os::dmesg_log("LittleFS: mounted rootfs (mtdblock3) on /");
    if (port::sd_dir()) os::dmesg_log("mmc0: SD card mounted on /mnt/sd (vfat)");
    // init gets a big stack: it runs the boot and the login dialogue
    xTaskCreatePinnedToCore(init_main, "init", 16384, nullptr, 3, nullptr, 1);
}
