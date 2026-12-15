// SUNCOAST, the CYD: the city in 3D. The Cardputer sends the camera, the cars and the people 60
// times a second; this side builds the frame on core 1 and draws it in bands of rows, core 1 taking
// one band and core 0 the next, while the DMA sends the bands before them to the panel. It watches
// its own frame time and trades distance and detail for speed when it has to.
// -DCYD_S3, the CYD-S3: the link at 5 Mbaud on IO43/44 (either way round), each frame sent turned in step
// with the panel's refresh (cyd_s3_idf.cpp), and touch controls on the glass: a stick wherever the left
// thumb lands, and on the right ACT (get in / out), RUN (BRAKE in a car), HORN and CAM.
#include "ili9341.h"
#ifdef CYD_S3
#include "cyd_s3_idf.h"
#define LINK_BAUD cyds3::link_baud()
#else
#define LINK_BAUD SC_BAUD
#endif
#include "sc.h"
#include "render.h"
#include "ui.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_private/periph_ctrl.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <math.h>

static const uart_port_t PORT = UART_NUM_0;
static const int BAND = 20, NBANDS = SCR_H / BAND;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// a crash three starts running sends the CYD back to TinyDeck Home, so it never gets stuck here
RTC_NOINIT_ATTR static uint32_t s_magic, s_streak;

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

// ---------------------------------------------------------------- the link
static void link_init()
{
    if (uart_is_driver_installed(PORT)) uart_driver_delete(PORT);
    periph_module_reset(PERIPH_UART0_MODULE);
    periph_module_enable(PERIPH_UART0_MODULE);
    uart_config_t uc = {};
    uc.baud_rate = LINK_BAUD;
    uc.data_bits = UART_DATA_8_BITS;
    uc.parity = UART_PARITY_DISABLE;
    uc.stop_bits = UART_STOP_BITS_1;
    uc.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uc.source_clk = UART_SCLK_APB;
    uart_driver_install(PORT, 8192, 512, 0, nullptr, 0);
    for (int i = 0; i < 5 && uart_param_config(PORT, &uc) != ESP_OK; i++) vTaskDelay(pdMS_TO_TICKS(10));
#ifdef CYD_S3
    cyds3::link_pins(PORT);
#else
    uart_set_pin(PORT, 1, 3, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
#endif
    uart_set_baudrate(PORT, LINK_BAUD);
}
static void send(uint8_t type, const void *p, int n)
{
    uint8_t b[32];
    int len = sc_frame(b, type, p, n);
    uart_write_bytes(PORT, b, len);
}

// the latest state (copied whole when a frame of it arrives) and the words to show
static uint8_t s_state[SC_MAXPAY];
static int s_state_len;
static uint32_t s_heard, s_frames_in;
static char s_card[64], s_hint[64];
static float s_card_t = 99, s_card_len = 3;
static void poll_link()
{
    static ScParser ps;
    static uint8_t rx[1024];
    size_t avail = 0;
    uart_get_buffered_data_len(PORT, &avail);
    while (avail) {
        int n = uart_read_bytes(PORT, rx, avail < sizeof rx ? avail : sizeof rx, 0);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            tdk_home_feed(rx[i]);
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!sc_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = ms();
#ifdef CYD_S3
            cyds3::link_heard();
#endif
            if (type == SC_STATE && len >= (int)sizeof(ScState)) {
                const ScState &s = *(const ScState *)p;
                if ((int)(sizeof(ScState) + s.ncar * sizeof(ScCar) + s.nped * sizeof(ScPed)) <= len) {
                    memcpy(s_state, p, len);
                    s_state_len = len;
                    s_frames_in++;
                }
            } else if (type == SC_TEXT && len >= 2) {
                int n2 = len - 2 < 63 ? len - 2 : 63;
                if (p[0] == 0) { memcpy(s_card, p + 2, n2); s_card[n2] = 0; s_card_t = 0; s_card_len = p[1] / 10.0f; }
                else { memcpy(s_hint, p + 2, n2); s_hint[n2] = 0; }
            } else if (type == SC_BRIGHT && len >= 1) lcd::backlight(p[0] * 100 / 255);
        }
        uart_get_buffered_data_len(PORT, &avail);
    }
}

#ifdef CYD_S3
// ---------------------------------------------------------------- the touch controls
// A stick that appears where the left thumb lands (its push, past a dead zone, is W A S D), and round
// buttons down the right edge. Two fingers at once: the stick and a button. What is held goes to the
// Cardputer every 16 ms while the glass is touched (SC_PAD), presses once.
enum { TB_CAM, TB_HORN, TB_RUN, TB_ACT, TB_COUNT };
struct TBtn { int16_t x, y, r; };
static const TBtn TBTN[TB_COUNT] = {{292, 28, 16}, {292, 128, 17}, {244, 204, 20}, {290, 186, 25}};
static volatile bool s_stick_on;
static volatile int16_t s_stick_x, s_stick_y, s_stick_dx, s_stick_dy;
static volatile uint8_t s_btn_held;   // bit per TB_
static volatile uint32_t s_touch_at;  // the last touch (the controls fade out a while after)
static volatile bool s_in_car;

static int btn_at(int x, int y)
{
    for (int b = 0; b < TB_COUNT; b++) {
        int dx = x - TBTN[b].x, dy = y - TBTN[b].y, r = TBTN[b].r + 10;   // a little bigger than drawn
        if (dx * dx + dy * dy <= r * r) return b;
    }
    return -1;
}

static void touch_task(void *)
{
    uint8_t was_btn = 0;
    bool any_was = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(16));
        int xs[2], ys[2];
        int n = cyds3::touch_read(xs, ys);
        uint8_t btn = 0;
        bool stick = false;
        int si = -1, best = 1 << 30;   // the finger on the stick: the one nearest it, or a new one left of the buttons
        for (int i = 0; i < n; i++) {
            int b = btn_at(xs[i], ys[i]);
            if (b >= 0) { btn |= 1 << b; continue; }
            if (s_stick_on) {
                int ex = xs[i] - (s_stick_x + s_stick_dx), ey = ys[i] - (s_stick_y + s_stick_dy), e = ex * ex + ey * ey;
                if (e < best) { best = e; si = i; }
            } else if (xs[i] < 214 && si < 0) si = i;   // (the right edge's gaps: nothing)
        }
        if (si >= 0) {
            int i = si;
            stick = true;
            if (!s_stick_on) { s_stick_x = (int16_t)xs[i]; s_stick_y = (int16_t)ys[i]; s_stick_on = true; }
            int dx = xs[i] - s_stick_x, dy = ys[i] - s_stick_y;
            const int R = 44;   // the stick's reach: the origin follows a thumb that goes past it
            float d = sqrtf((float)(dx * dx + dy * dy));
            if (d > R) {
                s_stick_x = (int16_t)(xs[i] - dx * R / d); s_stick_y = (int16_t)(ys[i] - dy * R / d);
                dx = xs[i] - s_stick_x; dy = ys[i] - s_stick_y;
            }
            s_stick_dx = (int16_t)dx; s_stick_dy = (int16_t)dy;
        }
        if (!stick) s_stick_on = false;
        s_btn_held = btn;
        bool any = n > 0;
        if (any) s_touch_at = ms();
        if (any || any_was) {
            uint8_t held = 0, pressed = 0;
            if (s_stick_on) {
                const int DEAD = 10;
                if (s_stick_dy < -DEAD) held |= PAD_FWD;
                if (s_stick_dy > DEAD) held |= PAD_BACK;
                if (s_stick_dx < -DEAD) held |= PAD_LEFT;
                if (s_stick_dx > DEAD) held |= PAD_RIGHT;
            }
            if (btn & (1 << TB_RUN)) held |= PAD_SPRINT;
            uint8_t down = btn & ~was_btn;   // pressed just now
            if (down & (1 << TB_ACT)) pressed |= PADP_ACTION;
            if (down & (1 << TB_CAM)) pressed |= PADP_CAM;
            if (down & (1 << TB_HORN)) pressed |= PADP_HORN;
            uint8_t m[2] = {held, pressed};
            send(SC_PAD, m, 2);
        }
        was_btn = btn;
        any_was = any;
    }
}

static void controls(const Surf &s)
{
    uint32_t since = ms() - s_touch_at;
    if (s_touch_at == 0) since = 0;   // shown from the start, so they are found
    if (since > 9000) return;
    int fade = since < 6000 ? 32 : (int)(32 - (since - 6000) * 32 / 3000);   // then they fade
    static const char *const NAMES[TB_COUNT] = {"CAM", "HORN", "RUN", "ACT"};
    for (int b = 0; b < TB_COUNT; b++) {
        const TBtn &t = TBTN[b];
        if (t.y + t.r < s.y0 || t.y - t.r >= s.y1) continue;
        if (b == TB_HORN && !s_in_car) continue;
        bool on = s_btn_held & (1 << b);
        ui::disc(s, t.x, t.y, t.r, on ? 0xFFD04A : 0x0A0E14, (on ? 22 : 14) * fade / 32);
        ui::disc(s, t.x, t.y, t.r - 2, on ? 0xFFD04A : 0x1A2230, (on ? 16 : 10) * fade / 32);
        const char *w = b == TB_RUN && s_in_car ? "BRAKE" : b == TB_ACT && s_in_car ? "EXIT" : NAMES[b];
        int tw = ui::text_w(w, 0);
        ui::text(s, t.x - tw / 2, t.y + 4, w, on ? 0x101010 : 0xF0F0F0, 0, 1, !on, fade);
    }
    if (s_stick_on) {
        int cx = s_stick_x, cy = s_stick_y;
        if (cy + 44 >= s.y0 && cy - 44 < s.y1) {
            ui::disc(s, cx, cy, 40, 0x0A0E14, 10);
            ui::disc(s, cx + s_stick_dx, cy + s_stick_dy, 18, 0xF0F0F0, 16);
        }
    }
}
#endif

// the words over the 3D: the district's name when you arrive, what you can do
static void overlay(uint16_t *col, int y0, int y1)
{
    Surf s{col, SCR_W, y0, y1, true};
#ifdef CYD_S3
    controls(s);
#endif
    if (s_card[0] && s_card_t < s_card_len) {
        float a = fminf(1, fminf(s_card_t * 3, (s_card_len - s_card_t) * 2));
        if (y0 < 70) {
            int al = (int)(a * 32);
            int w = ui::text_w(s_card, 2, 1);
            ui::text(s, SCR_W / 2 - w / 2, 46, s_card, 0xFFF4DC, 2, 1, true, al);
        }
    }
    if (s_hint[0] && y1 > SCR_H - 40) {
        int w = ui::text_w(s_hint, 1) + 16;
        ui::rrect(s, SCR_W / 2 - w / 2, SCR_H - 30, w, 20, 7, 0x0A0E14, 20);
        ui::text(s, SCR_W / 2 - w / 2 + 8, SCR_H - 15, s_hint, 0xFFD04A, 1);
    }
}

// ---------------------------------------------------------------- the two cores' bands
static uint16_t *s_col[4];
static uint32_t *s_z[2];
static SemaphoreHandle_t s_go, s_done;
static volatile int s_band1;
static void band_task(void *)
{
    esp_task_wdt_add(nullptr);
    for (;;) {
        esp_task_wdt_reset();
        if (xSemaphoreTake(s_go, pdMS_TO_TICKS(1000)) != pdTRUE) continue;
        int b = s_band1;
        uint16_t *c = s_col[b & 3];
        rnd::band(c, s_z[1], b * BAND, b * BAND + BAND);
        overlay(c, b * BAND, b * BAND + BAND);
        xSemaphoreGive(s_done);
    }
}
static void draw()
{
    lcd::frame_begin();
    for (int b = 0; b < NBANDS; b += 2) {
        s_band1 = b + 1;
        xSemaphoreGive(s_go);
        uint16_t *c = s_col[b & 3];
        rnd::band(c, s_z[0], b * BAND, b * BAND + BAND);
        overlay(c, b * BAND, b * BAND + BAND);
        xSemaphoreTake(s_done, portMAX_DELAY);
        lcd::band(s_col[b & 3], BAND);
        lcd::band(s_col[(b + 1) & 3], BAND);
        poll_link();
    }
    lcd::wait();
}

// before the Cardputer speaks: a slow turn above Ocean Drive
static int attract(uint8_t *buf, float t)
{
    ScState &s = *(ScState *)buf;
    memset(&s, 0, sizeof s);
    float a = t * 0.08f;
    s.eye[0] = 1530 + sinf(a) * 40; s.eye[1] = 14; s.eye[2] = 770 + cosf(a) * 40;
    s.at[0] = 1536; s.at[1] = 4; s.at[2] = 770;
    s.fov = 0.85f;
    return sizeof s;
}

extern "C" void app_main()
{
    if (s_magic != 0x5C0A57u) { s_magic = 0x5C0A57u; s_streak = 0; }
    esp_reset_reason_t why = esp_reset_reason();
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    s_streak = crashed ? s_streak + 1 : 0;
    if (s_streak >= 3) {
        s_streak = 0;
        const esp_partition_t *home = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (home && home != esp_ota_get_running_partition()) { esp_ota_set_boot_partition(home); esp_restart(); }
    }
#ifdef CYD_S3
    nvs_flash_init();   // (what Home learned about the board: which way round the link is, the panel's VCOM)
#endif
    link_init();
    esp_task_wdt_config_t wc = {};
    wc.timeout_ms = 5000;
    wc.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&wc) != ESP_OK) esp_task_wdt_init(&wc);
    esp_task_wdt_add(nullptr);
    nvs_flash_init();
    lcd::init();
#ifdef CYD_S3
    if (cyds3::touch_begin()) xTaskCreatePinnedToCore(touch_task, "touch", 3072, nullptr, 4, nullptr, 0);
#endif
    for (int i = 0; i < 4; i++) s_col[i] = (uint16_t *)heap_caps_malloc(SCR_W * BAND * 2, MALLOC_CAP_DMA);
    for (int i = 0; i < 2; i++) s_z[i] = (uint32_t *)heap_caps_malloc(SCR_W * BAND * 4, MALLOC_CAP_8BIT);
    bool ok = s_col[0] && s_col[1] && s_col[2] && s_col[3] && s_z[0] && s_z[1] && rnd::init();
    if (!ok) {
        lcd::fill(0x00F8);   // not enough memory: a red screen rather than a crash loop
        for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); esp_task_wdt_reset(); }
    }
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    // the main loop runs on core 0: the other half of every pair of bands is drawn on core 1
    xTaskCreatePinnedToCore(band_task, "band", 8192, nullptr, 5, nullptr, 1);
    vTaskPrioritySet(nullptr, 5);
    send(SC_REQ, nullptr, 0);
    esp_ota_mark_app_valid_cancel_rollback();
    int64_t prev = esp_timer_get_time();
    uint32_t frames_seen = 0, frames_at = ms(), req_at = 0, fps_at = ms(), fps = 0;
    float frame_ms = 30, build_ms = 5, t = 0, detail = 0.8f;
    static uint8_t frame[SC_MAXPAY];
    for (;;) {
        poll_link();
        int64_t now_us = esp_timer_get_time();
        float dt = (now_us - prev) / 1e6f;
        prev = now_us;
        if (dt > 0.1f) dt = 0.1f;
        t += dt;
        s_card_t += dt;
        uint32_t now = ms();
#ifdef CYD_S3
        if (!s_heard) cyds3::link_try_other(PORT);   // nothing heard yet: maybe the wires are the other way round
#endif
        if (s_frames_in != frames_seen) { frames_seen = s_frames_in; frames_at = now; }
        else if (now - frames_at > 2500 && s_frames_in) { frames_at = now; link_init(); }
        if (now - s_heard > 1500 && now - req_at > 1000) { req_at = now; send(SC_REQ, nullptr, 0); }
        esp_task_wdt_reset();
        // this frame's state: the Cardputer's latest, or the view before it speaks
        int len;
        if (s_state_len && now - s_heard < 1500) { len = s_state_len; memcpy(frame, s_state, len); }
        else { len = attract(frame, t); s_hint[0] = 0; }
        const ScState &st = *(const ScState *)frame;
        const ScCar *cars = (const ScCar *)(frame + sizeof(ScState));
        const ScPed *peds = (const ScPed *)(frame + sizeof(ScState) + st.ncar * sizeof(ScCar));
#ifdef CYD_S3
        {   // the buttons say what they do: in a car, BRAKE and EXIT (and the horn)
            bool in = false;
            for (int i = 0; i < st.ncar; i++) in |= (cars[i].flags & CF_PLAYER) != 0;
            s_in_car = in;
        }
#endif
        int64_t t0 = esp_timer_get_time();
        rnd::frame(st, cars, peds, t);
        int64_t t1 = esp_timer_get_time();
        draw();
        float took = (esp_timer_get_time() - t0) / 1000.0f;
        build_ms += ((t1 - t0) / 1000.0f - build_ms) * 0.1f;
        frame_ms += (took - frame_ms) * 0.1f;
        // detail follows the frame time: aim for about 25 frames a second
        if (frame_ms > 42) detail = detail > 0.45f ? detail - 0.02f : 0.45f;
        else if (frame_ms < 34) detail = detail < 1.0f ? detail + 0.01f : 1.0f;
        rnd::detail(detail);
        fps++;
        if (now - fps_at > 2000) {
            // fps, triangles/32, free KB, then ms to build a frame, ms for all of it, detail %
            uint8_t m[7] = {(uint8_t)(fps * 1000 / (now - fps_at)), (uint8_t)(rnd::tris() / 32), 0, 0,
                            (uint8_t)fminf(255, build_ms), (uint8_t)fminf(255, frame_ms), (uint8_t)(detail * 100)};
            uint16_t kb = (uint16_t)(heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024);
            memcpy(m + 2, &kb, 2);
            send(SC_FPS, m, 7);
            fps = 0;
            fps_at = now;
        }
    }
}
