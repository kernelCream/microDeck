// TinyDeck Home on the CYD-C5: runs ../cyd/src's setup() and loop() as Arduino would, and adds a test
// console on the USB port (the link to the Cardputer is UART0, so the USB port is free):
//
//   shot          the screen as hex (tools/c5link.py turns it into a PNG)
//   tap X Y       a touch at screen (X, Y), as if a finger did it
//   info          memory, link counters
//   anything else that arrives as a link frame (A5 48 ...) is taken as if it came from the Cardputer,
//   and the answers go back over USB too: tools/c5link.py plays the Cardputer from the PC
#include <Arduino.h>
#include "nvs_flash.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "gfx.h"
#include "cyd_c5_board.h"
#include "view_cyd.h"
#include <stdio.h>

void setup();
void loop();
void c5_dump_status();   // main.cpp
extern uint32_t g_cyd_rx, g_cyd_tx, g_cyd_frames_in, g_cyd_link_errors;

static uint16_t *s_fb;   // the screen as last sent (PSRAM)
static void on_push(int y, int w, int h, const void *px)
{
    if (s_fb && w == 320 && y >= 0 && y + h <= 240) memcpy(s_fb + y * 320, px, (size_t)w * h * 2);
}


extern "C" void usb_command(const char *line)
{
    int x, y;
    if (!strcmp(line, "shot") && s_fb) {
        usb_link_mute(true);
        printf("\nSHOT 320 240\n");
        static char row[320 * 4 + 1];
        static const char *hx = "0123456789abcdef";
        for (int r = 0; r < 240; r++) {
            const uint8_t *p = (const uint8_t *)(s_fb + r * 320);
            for (int i = 0; i < 640; i++) { row[i * 2] = hx[p[i] >> 4]; row[i * 2 + 1] = hx[p[i] & 15]; }
            row[1280] = 0;
            printf("%s\n", row);
            if ((r & 15) == 15) vTaskDelay(1);
        }
        printf("END\n");
        usb_link_mute(false);
    } else if (sscanf(line, "tap %d %d", &x, &y) == 2) {
        c5_fake_x() = x, c5_fake_y() = y;
        c5_fake_until() = millis() + 120;
        printf("ok tap\n");
    } else if (!strcmp(line, "bench")) {
        // what a home frame costs, piece by piece, drawn into a whole-screen sprite in PSRAM
        static LGFX_Sprite spr;
        if (!spr.getBuffer()) { spr.setColorDepth(16); spr.setPsram(true); spr.createSprite(320, 240); }
        Gfx g{&spr, 0};
        Status st = {};
        st.battery = 70; st.wifi = 2; st.rssi = -60; st.wx.state = WX_OK; st.wx.code = 2; st.wx.is_day = 1; st.wx.t10 = 180;
        snprintf(st.wx.city, sizeof st.wx.city, "Lisbon");
        CydHomeAnim an;
        auto T = [](const char *name, int n, auto fn) {
            fn();   // once to warm caches
            int64_t t0 = esp_timer_get_time();
            for (int i = 0; i < n; i++) fn();
            printf("bench %-28s %8.0f us\n", name, (esp_timer_get_time() - t0) / (double)n);
        };
        T("fillScreen 320x240", 10, [&] { spr.fillScreen(th::BG); });
        T("vgrad 320x180", 10, [&] { g.vgrad(0, 0, 320, 180, 0x2124, th::BG); });
        T("sround 88x92 r22", 10, [&] { g.sround(48, 88, 88, 92, 22, 0x39E7); });
        T("sround 296x35 r13 (dock)", 10, [&] { g.sround(12, 202, 296, 35, 13, 0x39E7); });
        T("sround 20x20 r5", 50, [&] { g.sround(100, 200, 20, 20, 5, 0x39E7); });
        T("draw_tile 92", 10, [&] { draw_tile(g, 3, 92, 128, 92, APPS[3].accent, 1.0f); });
        T("draw_tile 20 (dock)", 50, [&] { draw_tile(g, 4, 150, 219, 20, APPS[4].accent, 0.8f, 0.5f); });
        T("text clock (f_huge)", 10, [&] { g.text(16, 8, "02:32", th::f_huge(), th::TEXT); });
        T("text name (f_big)", 10, [&] { g.text(152, 119, "IR Remote", th::f_big(), th::TEXT); });
        T("text small x3", 10, [&] { g.text(306, 45, "Lisbon", th::f_small(), th::TEXT, lgfx::middle_right); g.text(306, 57, "Partly cloudy 22/12", th::f_small(), th::DIM, lgfx::middle_right); g.text(152, 106, "TOOLS", th::f_small(), th::DIM); });
        T("weather icon", 10, [&] { wx::wx_icon(g, 2, 1, 250, 24, 30, 0x1082); });
        an.pos = 3; T("cyd_draw_home (still)", 5, [&] { cyd_draw_home(g, st, 3, an); });
        an.pos = 3.5f; T("cyd_draw_home (mid-move)", 5, [&] { cyd_draw_home(g, st, 3, an); });
        {   // the same in internal RAM, as 48-row bands (5 make a frame)
            static LGFX_Sprite band;
            if (!band.getBuffer()) { band.setColorDepth(16); band.setPsram(false); band.createSprite(320, 48); }
            T("INTERNAL vgrad 320x48", 10, [&] { Gfx b{&band, 0}; b.vgrad(0, 0, 320, 48, 0x2124, th::BG); });
            T("INTERNAL draw_tile 92 (part)", 10, [&] { Gfx b{&band, 96}; draw_tile(b, 3, 92, 128, 92, APPS[3].accent, 1.0f); });
            an.pos = 3.5f;
            T("INTERNAL home, 5 bands of 48", 5, [&] { for (int by = 0; by < 240; by += 48) { band.fillScreen(th::BG); Gfx b{&band, by}; cyd_draw_home(b, st, 3, an); } });
            T("INTERNAL hash 5 bands", 10, [&] { for (int k = 0; k < 5; k++) { const uint32_t *p = (const uint32_t *)band.getBuffer(); uint32_t h = 2166136261u; for (int i = 0; i < 320 * 48 / 2; i++) h = (h ^ p[i]) * 16777619u; if (h == 1) printf("."); } });
        }
        T("hash 320x240 (PSRAM)", 10, [&] { const uint32_t *p = (const uint32_t *)spr.getBuffer(); uint32_t h = 2166136261u; for (int i = 0; i < 320 * 240 / 2; i++) h = (h ^ p[i]) * 16777619u; if (h == 1) printf("."); });
    } else if (!strcmp(line, "status")) {
        c5_dump_status();
    } else if (!strcmp(line, "info")) {
        const esp_partition_t *run = esp_ota_get_running_partition();
        printf("info running %s heap %u psram %u link rx %u tx %u frames %u errors %u usb-link %d\n", run ? run->label : "?", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)g_cyd_rx, (unsigned)g_cyd_tx, (unsigned)g_cyd_frames_in,
               (unsigned)g_cyd_link_errors, usb_link_active());
    }
}

static void loop_task(void *)
{
    setup();
    for (;;) loop();
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    s_fb = (uint16_t *)heap_caps_calloc(320 * 240, 2, MALLOC_CAP_SPIRAM);
    gfx_push_hook() = on_push;
    usb_link_start();
    xTaskCreate(loop_task, "loopTask", 16384, nullptr, 1, nullptr);
}
