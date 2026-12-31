// Tandem's Core 2: the computer. Brings the board up, then hands over to the kernel and the desktop (os/).
#include "board.h"
#include "gfx.h"
#include "init.h"
#include "os.h"
#include "port.h"
#include "wm.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <atomic>
#include <stdio.h>

// The board's USB is a serial console, as on any small Linux machine: press Enter there and log in.
static std::atomic<bool> s_knock{false};
static void usb_in(void *)
{
    char b[128];
    for (;;) {
        const int n = usb::read(b, sizeof b);
        if (n <= 0) continue;
        if (!s_knock) { s_knock = true; os::notify_all(); continue; }
        os::tty_input(b, (size_t)n, os::console_tty());
    }
}
static int getty()
{
    os::tty_set_fg(os::self()->pgid);   // or it would be a background job, and stopped when it reads
    for (;;) {
        s_knock = false;
        while (!s_knock) os::wait_change(1000);
        init::login_session(true);
        os::printf("\n");
        os::flush();
    }
}

extern "C" void app_main()
{
    if (nvs_flash_init() == ESP_ERR_NVS_NO_FREE_PAGES) printf("nvs is full\n");   // left alone: it may be Home's
    // run from one of microDeck Home's slots, the next start is Home's again
    const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    const bool trial = home && home != esp_ota_get_running_partition();
    if (trial) esp_ota_set_boot_partition(home);
    port::image_size();
    port::memory_map();         // and this one switches the cache off for a moment

    panel::init();
    os::kernel_init();
    if (!dev::mount_root()) {
        Gfx g(disp::back(), 320, 240);
        g.fill(hex(0x101418));
        g.text_in({0, 70, 320, 30}, "No place for files", F16, hex(0xE8EAED), CENTER);
        g.wrap({40, 110, 240, 90}, "Core 2's storage has something in it that Tandem can't read, so it was left alone. Going back to Home.", F12, hex(0x9AA0A6));
        disp::flip(0, 240), disp::light(70, 70);
        vTaskDelay(pdMS_TO_TICKS(12000));
        esp_restart();
    }
    sdvfs::init();
    c1::attach(wire::open());
    usb::open();
    os::console_tty()->name = "ttyGS0";
    os::tty_set_output(port::console_write);
    init::boot_desktop(wm::start);
    touch::start();
    if (!home) esp_ota_mark_app_valid_cancel_rollback();
    xTaskCreate(usb_in, "usb", 4096, nullptr, 4, nullptr);
    os::spawn("getty", "/sbin/agetty ttyGS0", 12 * 1024, 0, getty, [](os::Proc *p) { p->ppid = 1, p->sid = p->pgid = p->pid; p->ctty = os::console_tty(); p->fd[0] = p->fd[1] = p->fd[2] = os::tty_file(os::console_tty()); });
    // Core 1 gone for long is Core 1 back in Home: follow it
    for (int gone = 0; trial; gone = c1::status().online ? 0 : gone + 1) { if (gone > 12) port::reboot(); vTaskDelay(pdMS_TO_TICKS(1000)); }
}
